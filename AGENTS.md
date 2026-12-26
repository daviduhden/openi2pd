<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: AGENTS.

Documents project documentation.

-->

# Subagent operating instructions

For release preparation, compare the product version, last public
archive and installed formula independently. A passing formula test
before publication can exercise older sources. Keep the exact source
digest with the result and repeat after the archive transition.

## Reply routing and storage authority

Review absent routes separately from explicitly invalid tunnel IDs.
Check the production parser and differential peer together. For Android
storage, distinguish a persisted selection, a root issued by the broker
and a handle registered by a particular native payload. Verify all three
before attributing a failed operation to provider behavior.

This file is for agents working in this repository. It is not user-facing
documentation.

## Mandatory operating policy

These rules bind the coordinator and every subagent for code, tests,
documentation, configuration, tooling, releases and reviews. Detailed
procedures live in the sections below and in `.agents/skills/`; they must
not contradict this policy.

- Before modifying code or any maintained file for non-trivial work, launch
  at least one read-only reconnaissance subagent whenever subagents are
  available, and use specialized subagents from the start for significant
  work. Trivial edits MAY avoid unnecessary subagents, but MUST still follow
  the active-prompt and synchronization policy. Split broad
  work among subagents with disjoint file ownership; if subagents are
  unavailable, report the limitation and continue authorized static work
  directly rather than abandoning pending tasks or substituting local
  builds/tests for delegated work. Follow `## Sequential prompt execution
  and subagent coordination` for all prompt, ownership and synchronization
  rules.
- Consult `TODO.md`, `ROADMAP.md`, `PROGRESS.md`, the applicable
  `AGENTS.md`/`SKILL.md` instructions and relevant technical records first.
  Reconcile task IDs, status and evidence instead of repeating completed work
  or reporting stale limitations.
- The coordinator assigns independent files, forbids concurrent edits to the
  same file, reviews every subagent result and diff, adapts shared
  interfaces, and integrates only verified changes. Subagents stay inside
  their assigned scope and report proposed tracking rows to the coordinator.
- Implement real fixes and prepared regressions for demonstrated in-scope
  defects; do not stop at an exclusively descriptive audit unless the user
  explicitly requests a read-only review. Record out-of-scope findings as
  independent proposals without silently fixing them.
- Treat every compile or link error, warning (including warnings in
  successful jobs), crash, test failure or sanitizer/fuzzer diagnostic as a
  root-cause investigation trigger, not only a file-local symptom. Analyze
  historical CI evidence and search the repository for semantically
  equivalent patterns across consumers, overloads, templates, macros,
  scripts, configurations, platform branches and similarly designed
  components, and correct all justified instances before declaring the
  change complete. Never consider a correction finished merely because the
  original diagnostic disappeared. Prepare focused regressions, update the
  CI and problem inventories, and keep static implementation distinct from
  manual CI validation.
- Deep refactorings are allowed and expected when they produce a complete
  design: internal API breaks, ownership changes, moves and build-graph
  changes may temporarily break compilation because CI owns compilation.
  Never sacrifice security, interoperability or correctness for a locally
  buildable tree.
- Never compile, configure builds, run tests, sanitizers, fuzzers, Gradle,
  Doxygen/Javadoc generation or other dynamic checks locally, including
  compiler `-fsyntax-only` invocations. All dynamic validation belongs to
  manually dispatched GitHub Actions workflows only.
- Examine historical GitHub Actions errors, warnings, skips and failures
  with read-only GitHub CLI (`gh`) during triage and before declaring a
  warning or failure closed, including successful jobs. Do not dispatch,
  rerun, cancel or mutate remote workflows, artifacts or releases without
  explicit authorization; never copy secrets or full logs into the tree.
- Fix warning and failure causes instead of hiding them with suppressions,
  unjustified casts, reduced diagnostic levels, deleted tests or ignored
  failures. Prepare strict manual CI policies for first-party code and keep
  the warning/failure inventory current.
- Permit preventive static compile/link audits without invoking a compiler,
  even syntax-only, and prepare focused regressions plus manual CI
  validation for every corrected defect.
- For long-running stability work, investigate initialization, configuration,
  reconnect/reload/restart, shutdown/drain, resource exhaustion, persistence
  corruption and failure recovery across all affected subsystems, and
  prepare extended recovery tests for manual CI.
- Keep the modern language policy mandatory: prefer advanced C++23 and Java
  25 facilities with explicit contracts and tests even without immediate
  performance gains, while respecting documented toolchain and Android API
  availability limits.
- Develop only on `main`; never create version branches. Releases are
  immutable annotated `vX.Y.Z` tags on manually validated main commits.
- Never create commits, pushes, tags, releases, worktrees or temporary
  commits without explicit user authorization for the coordinator; subagents
  never perform Git or release operations. Use the configured Git identity
  and never attribute authorship or co-authorship to an agent or add
  agent/co-author/generated-by trailers.
- Keep static implementation (`Implemented / static`,
  `Pending CI compilation`, `Pending CI tests`) distinct from real manual CI
  validation (`Validated by CI`). Never present code inspection or an earlier
  run as validation of current changes.
- Review and update `AGENTS.md`, the applicable `SKILL.md`/references and
  `TODO.md`/`ROADMAP.md`/`PROGRESS.md` after every relevant modification,
  including this policy itself; remove contradictory or obsolete statements
  without discarding still-valid technical knowledge. The coordinator owns
  shared instruction, skill, reference and tracking edits and MAY assign a
  narrow update to one subagent; other subagents MUST report proposed
  instruction, skill and tracking changes to the coordinator and MUST NOT
  edit those shared files unassigned.

## Sequential prompt execution and subagent coordination

**ONE PROMPT AT A TIME.**
**MULTIPLE SUBAGENTS PER PROMPT.**
**MANDATORY SYNCHRONIZATION BEFORE COMPLETION.**
**NO ORPHANED SUBAGENTS.**
**NO PREMATURE FINAL RESPONSES.**
**NO EXECUTION OF SUBSEQUENT INDEPENDENT PROMPTS UNTIL THE CURRENT PROMPT HAS FULLY TERMINATED.**

This permanent policy binds the coordinator and every subagent. `MUST`,
`MUST NOT`, `SHOULD` and `MAY` are normative. The coordinator is the final
owner of the active prompt even when work is delegated. Operational
procedures, templates and scenario handling belong to the
`openi2pd-agent-coordination` skill; they MUST remain consistent with this
section, which is the single normative owner.

### Prompt sequencing and classification

- Each independent user prompt is one work unit. The coordinator MUST process
  exactly one active independent prompt at a time and MUST NOT begin,
  plan, delegate or mix work from a later independent prompt while the
  current prompt remains unfinished.
- When the environment exposes multiple queued independent prompts and lets
  the coordinator control ordering, the coordinator MUST process them FIFO.
- A later independent prompt in the queue MUST remain untouched until the
  current prompt has passed the synchronization barrier and emitted its
  complete final response.
- A clarification, extension or correction from the user about the active
  prompt is part of that prompt. The coordinator MUST incorporate it
  immediately, update the plan and task registry, and adjust subagent
  assignments before continuing.
- An explicit user cancellation, interruption or priority change has
  immediate precedence. The coordinator MUST stop initiating canceled work,
  close or reconcile affected subagents and internal operations, preserve
  valid work, and report cancellation status after cleanup; it MUST NOT leave
  orphaned agents or start the next independent prompt before cleanup.
- If classification is ambiguous, a new message counts as a clarification,
  extension or correction only when it explicitly refers to the active task
  or its scope; otherwise it MUST remain a queued independent prompt. An
  explicit user priority change or cancellation still takes immediate
  precedence and MUST be handled directly.
- The coordinator MUST NOT abandon an active prompt merely because another
  prompt is pending or a subagent wait is taking long. It MUST NOT treat a
  timeout as evidence that a subagent or operation has completed.

### Mandatory subagent use

- For any significant task, and whenever subagents are available, the
  coordinator MUST launch specialized subagents from the start and use
  parallel reconnaissance, investigation, architecture review, static
  analysis, dependency discovery, independent component implementation,
  code review, defensive security audit, regression detection, platform
  compatibility review, documentation review, independent verification and
  test/CI analysis as applicable.
- The coordinator SHOULD exploit available concurrency efficiently, but MUST
  avoid unnecessary subagents for trivial work and artificial splits that
  require excessive coordination.
- If a concurrency limit is reached, the coordinator MUST organize work into
  successive waves and continue pending work later; temporary lack of agent
  capacity MUST NOT justify abandoning tasks.
- Every subagent assignment MUST pass the applicable `AGENTS.md` policy and
  explicit scope, file ownership, deliverables and return format. Subagents
  MUST follow the same static-only, no-local-build/test and no-Git rules as
  the coordinator.
- A subagent MAY create descendant subagents only when its assignment
  explicitly permits subdelegation. The parent subagent MUST then apply this
  entire policy, track descendants, and MUST NOT consider its own task
  complete while a descendant is active or its result remains unintegrated.
- Subagents MUST NOT perform commits, pushes, tags, releases, worktrees or
  temporary commits, MUST NOT modify files outside their assigned scope and
  MUST NOT start work for a subsequent independent prompt.
- Subagents MUST NOT build, compile, configure, run tests, sanitizers,
  fuzzers, Gradle or other dynamic checks locally; the static-only local
  policy remains in force. Authorized CI dispatch follows the explicit user
  authorization rules in this file.
- If the environment provides no subagent facility or the available tool
  cannot express subagents, the coordinator MUST report that limitation and
  continue with the authorized work directly under all static-only rules
  rather than abandoning pending tasks. It MUST NOT pretend a delegated
  agent exists.

### Coordinator responsibilities

The coordinator MUST interpret every requirement of the active prompt,
prepare a complete work plan, identify dependencies, split the work into
independent units, assign explicit owners and write scopes, supervise
subagent progress, perform useful non-overlapping work while subagents are
active, resolve conflicts, integrate all compatible results, review every
subagent report and diff, verify the original objectives, confirm that every
subagent and descendant has terminated, and emit the final response only
after the synchronization barrier. Delegation NEVER transfers final
responsibility to a subagent.

### File ownership and conflict prevention

- Before distributing work, the coordinator MUST assign clear ownership of
  files, directories, modules and components.
- Read-only investigations MAY run in parallel. Two agents MUST NOT edit the
  same file concurrently.
- When possible, each component or file set MUST have one writing owner.
  Changes to shared interfaces and transversal files MUST be coordinated
  first and assigned to one writer.
- If two tasks require incompatible changes, the coordinator MUST execute
  them sequentially within the active prompt.
- Every agent MUST preserve preexisting user changes, inspect `git status`
  and `git diff` before editing, stay inside its assigned scope and MUST NOT
  revert or overwrite another agent's work without explicit authorization.
- Subagents MUST NOT commit or push independently. Only the coordinator MAY
  perform authorized Git or release operations under the Hard rules below.

### Task registry and tracking

The coordinator MUST maintain an updated registry for the active prompt and
its subagents, including every descendant, with at least: identifier;
objective; owner; dependencies; scope; state; result; pending verifications;
and blockers. States MUST be equivalent to `PENDING`, `RUNNING`, `WAITING`,
`COMPLETED`, `FAILED`, `BLOCKED`, `CANCELLED`, `INTEGRATED` and `VERIFIED`.

The registry SHOULD use the environment's internal planning/tracking tools
and SHOULD NOT add temporary tracking files to the repository unless a task
requires them. The registry MUST be sufficient to reconstruct the active
task state after a context compaction, including active subagent identities
and pending dependencies. `TODO.md`/`ROADMAP.md`/`PROGRESS.md` remain the
project's coordinator-owned external tracking files and follow their own
status vocabulary.

### Mandatory synchronization barrier

Before finalizing any prompt, the coordinator MUST perform this barrier for
every subagent and descendant created during the prompt:

1. Query the state of every created subagent.
2. Wait for all subagents that are still working.
3. Collect every result.
4. Review every report and diff.
5. Resolve detected errors.
6. Reassign incomplete work when necessary.
7. Integrate all compatible changes.
8. Verify the integrated result.
9. Confirm that no active subagent associated with the prompt remains.
10. Close subagents that are no longer needed when the environment supports
    it.

The barrier applies recursively to descendants created by subagents. A
subagent MUST NOT finish while descendants are active or results remain
unintegrated. The following are expressly prohibited: emitting a final
response while delegated or internal work is active; ignoring pending
results; treating delegation as completion; confusing a timeout with agent
completion; canceling subagents only to finish sooner; transferring
unfinished work to the next prompt; abandoning subagents after finishing the
coordinator's own part; or emitting provisional/final responses while
internal execution continues. Timeouts are progress-monitoring points, never
substitutes for effective synchronization.

### Failure and blocked work

If a subagent fails, blocks or returns an insufficient result, the
coordinator MUST investigate the cause, inspect completed work, preserve
valid changes, correct ambiguous instructions, resume the subagent when
possible, reassign work when appropriate, complete the work directly when
necessary, and repeat affected verifications. The coordinator MUST NOT
cancel a subagent solely because it is slow, SHOULD try compatible
alternatives before declaring a blocker, and SHOULD NOT retry infinitely
without changing strategy. If a part is materially impossible, the
coordinator MUST document the blocker, complete all independent tasks, ensure
no subagent is orphaned, and MUST NOT declare the blocked objective
completed.

### Phased execution

Complex prompts SHOULD proceed through: (1) parallel reconnaissance;
(2) consolidated planning and parallel implementation of independent units;
(3) integration and diff review; (4) independent review by fresh reviewers
when complexity warrants; (5) correction and authorized verification; and
(6) finalization only after the synchronization barrier and completion
checklist. The coordinator MUST NOT request approval between phases unless
the user expressly requires it or real authorization is needed.

### Long sessions and context compaction

The coordinator MUST maintain the plan, original objectives, relevant
partial results, active subagent identities and pending dependencies through
long sessions. After a context compaction, it MUST reconstruct the active
task from the registry and last verified checkpoint, recover subagent status
before creating replacements, avoid repeating completed investigations or
losing requirements, and continue the same prompt. Compaction is never
completion and MUST NOT reduce arbitrary scope or turn requested
implementation into a proposal.

### Background and internal operations

The synchronization requirement extends to local processes, asynchronous
commands, scripts, automated analyses, authorized remote CI builds/tests
(local builds and tests remain prohibited), generated files and delegated
operations. Before finalizing, the coordinator MUST verify that necessary
operations have finished and their results were reviewed, and MUST NOT leave
unjustified pending processes. An explicit user exception (for example,
dispatching a GitHub Actions workflow without following it to completion, or
starting a service that must remain active) MUST be respected and clearly
recorded; it does not authorize cancelling or hiding other work. This
section does not weaken the existing static-only local build/test, CI
dispatch, commit, push or release restrictions.

### Completion checklist

Before emitting the final response, the coordinator MUST verify:

- [ ] Every requirement of the active prompt has been reviewed.
- [ ] Every realizable task has been completed.
- [ ] No delegated task remains unsupervised.
- [ ] No active subagent remains for the prompt.
- [ ] No active descendant subagent remains.
- [ ] Every result has been collected.
- [ ] Every modification has been reviewed.
- [ ] Compatible changes have been integrated.
- [ ] Conflicts have been resolved.
- [ ] In-scope errors have been corrected.
- [ ] Authorized verifications have been performed.
- [ ] Possible regressions have been checked.
- [ ] Preexisting user changes have been preserved.
- [ ] Real blockers have been documented.
- [ ] No unjustified internal process remains pending.
- [ ] The final repository state has been checked.
- [ ] No subsequent independent prompt has been started.

If an applicable criterion remains pending and an authorized action can
resolve it, the coordinator MUST continue working.

### Tool compatibility and limits

Root `AGENTS.md` and `.agents/skills/` are the single tool-neutral
instruction sources for Codex-, OpenCode-style and other agent runtimes.
Agents MUST NOT create duplicate `.codex`, `.opencode`, `.claude` or other
tool-specific mirrors or modify global user configuration to implement this
policy. When a runtime exposes different subagent names, queue controls or
agent-closing capabilities, the coordinator MUST adapt through available
equivalent mechanisms, report the environment limitation, and never claim
that an unavailable facility was used. The `openi2pd-agent-coordination`
skill records the operational procedures and scenario checklist for these
tools.

## Stable releases on main

Develop only on `main`. Never create or maintain a version branch,
including `release/*`, `stable/*`, `beta/*`, a branch named `4.0.0` or
`v4.0.0`, or any similar or git-flow auxiliary branch. Stable version 4.0.0
is published as immutable tag `v4.0.0` on the manually validated `main`
commit `993377e84384c33cde1e343edfdc34dce2fcc51b`; future stable releases
use new immutable tags on validated `main` commits. Identify stable
releases by immutable annotated `vX.Y.Z` tags on the exact commit
validated by manual CI on main. Sign tags with the configured signing
identity whenever available. Never move, replace or delete a published
tag. A correction requires a new version and fresh validation. Preserve
the user's Git author, committer and signing configuration; use the
configured Git identity and never attribute authorship or co-authorship
to an agent or add agent, co-author or generated-by trailers. Preparation
grants no publication authority; only the coordinator may commit, push,
tag or publish a release after explicit user authorization, and subagents
never perform those operations.

Each release requires parallel reconnaissance by specialist subagents,
static-only local inspection, global searches for equivalent defects and
review of all failures, skips and warnings including successful jobs.
Compile and test exclusively in manual CI. Reproduce the source archive,
bind each platform bundle to the full SHA and verify its checksums and
notices. Record toolchain differences before claiming reproducible binaries.
Keep preparation, signing and publication separate. See
`.agents/skills/openi2pd-release/SKILL.md`, RELEASE.md and
docs/release/4.0.0-readiness.md for the evidence and decision procedure.

## Permanent priority policy: static-only local work

This policy applies to the coordinator and to every current and future
subagent. It overrides any earlier instruction that suggests local build or
test execution.

### No local builds or tests

Do not compile, link, configure a build, or execute tests locally. This
includes, without limitation:

- CMake configure/build and CTest.
- GNU make, BSD make and Ninja.
- Direct Clang, GCC, MSVC or other compiler invocations, including
  syntax-only checks.
- Existing test binaries, project binaries, benchmark tools and smoke tests.
- Gradle and Android builds.
- ASan, UBSan, TSan, fuzzing and integration runs.
- Installing dependencies in order to compile or run tests.

Do not perform a partial build "just to check" a change. Compilation and all
dynamic validation belong exclusively to manually dispatched GitHub Actions
workflows. Agents may prepare tests, edit CMake and workflows, and perform
static analysis without invoking a compiler or test binary.

### Implementation before local validation

The required workflow is:

1. Read the relevant code, specifications, Java reference and current diff.
2. Identify the complete architectural change.
3. Implement the solution, including broad internal API changes when needed.
4. Review affected interfaces statically.
5. Prepare or update tests and register them for CI.
6. Add them to the manual workflows.
7. Record risks and possible incompatibilities.
8. Continue with the next independent task.

Do not stop an implementation merely because it may not compile locally.
Do not ask for confirmation for ordinary technical changes or justified
architectural refactors. Do not replace a complete design with a temporary
workaround merely to keep the worktree artificially buildable.

Risky refactors are expressly allowed: deep architecture changes, large code
changes, internal API breaks, removal of obsolete code, library/executable
reorganisation, and C++23/Java 25/IPC changes that require later integration
fixes. Compilation and regression failures are identified and corrected in CI.
Never introduce deliberate vulnerabilities, data loss, cryptographic
weakening, or removal of security restrictions.

### CI is the only dynamic validator

All builds and tests run through GitHub Actions. Entry workflows, including
`.github/workflows/agent-maintenance.yml`, are manual-only
(`workflow_dispatch`). A dedicated `reusable-*.yml` workflow may use
`workflow_call` only when referenced by a manual `workflow_dispatch` workflow;
do not add `push`, `pull_request`, `schedule`, `repository_dispatch` or any
other automatic trigger. Do not attribute results from an earlier revision to
current local changes. Do not commit or
push without authorization. When changes exist only locally, prepare the tests
and leave their execution pending in CI.

Do not hide failures with `continue-on-error` or unjustified suppressions.
When CI reports a failure, fix the cause rather than deleting functionality,
disabling tests or indiscriminately reverting the new architecture.

For compile/link triage, record the exact run, job, commit SHA, platform/matrix
and first significant diagnostic. Compare the diagnosed file at that SHA with
the current tree before applying a fix; group cascading messages by root cause
and separate source errors from warnings-as-errors, test failures, packaging
checks and runner/dependency failures. A run that stopped before a target is
not evidence that the skipped target links successfully.
Every new CI compiler error or warning must trigger a root-cause analysis and
a repository-wide search for semantically equivalent patterns, including
other consumers, overloads, templates, macros and platform branches. Fix all
demonstrable instances and prepare focused regressions; do not stop at the
file named by the diagnostic. Keep observed diagnostics distinct from static
risks and third-party/toolchain messages in
`docs/ci/COMPILATION-ERRORS.md`, `COMPILATION-WARNINGS.md` and
`COMPILATION-PATTERNS.md`.
Apply the same process to every failed assertion, crash, exception, timeout,
deadlock, sanitizer report and fuzz finding. Inspect the complete exact-run
test output and sanitizer stack, classify product versus fixture versus runner
causes, search equivalent parser/lifetime/locking/platform seams globally,
and add a focused regression. A passing rerun or disappearance of the first
diagnostic does not close related findings; retain unresolved hypotheses and
their needed artifacts in `RUNTIME-ERRORS.md`, `TEST-FAILURES.md` and
`REGRESSION-PATTERNS.md` until evidence resolves them.
Retrieve successful sibling job logs as well as failed logs: an early compile
failure can hide later warnings, while a successful lane can expose them. Do
not infer that a skipped target or platform is clean from another job's
success.
An empty run-level log is not evidence of retention expiry. Retrieve its job
metadata and try each job log before classifying the evidence as unavailable.
For a failed regression, verify that fixture inputs satisfy the production
schema before attributing a later state-transition assertion to product code.
For reactor read fixtures, observe the real completion before asserting its
successor. A successful send followed by one nonblocking poll is not a
completion barrier; wait under one absolute bound without retrying the I/O.
A promise published before entering a lifecycle lock is not evidence that
revocation is waiting. Witness actual admission ownership and separately
verify post-revocation rejection; keep scheduler timing out of that claim.
Socket callback authority also does not serialize synchronous socket calls
with close/reopen. Audit object operations and nonblocking configuration as a
separate boundary, documenting lock order and keeping diagnostics outside it.
For socket backpressure failures, distinguish readiness thresholds from an
actual nonblocking write result. Review zero-budget admission separately from
deadline-bounded retries and inspect equivalent transports before fixing the
fixture or changing its timeout.
Nearest-export symbol names do not establish an internal loader cause.
Retain exact image/module identity and symbol provenance; keep any diagnostic
symbol-server lookup inside the original bounded collection deadline.
Phase markers identify where corruption was detected, not necessarily where
the invalid write occurred. Keep heap attribution open until the exact
stack/image evidence supports it. Inspect pinned VM actions for failure-time
copyback ordering: an always-upload step cannot collect files that never
left the guest, and diagnostic collection must preserve the original status.
When extending a cache beyond a global owner's lifetime, trace the deleters
of its values as well as the cache's own mutexes and containers. A retained
object with a borrowing pool deleter still depends on the shorter-lived pool.
Keep fixture shutdown explicit and assert release after deferred work drains;
do not remove production ownership edges to hide a fixture leak.
Include successful steps inside failed jobs in the warning review. Preserve
configure and build output even when CTest never starts; distinguish expected
negative feature probes from project diagnostics and record unavailable
logs or missing artifacts as evidence gaps, never as clean results.
Revisit historical runtime families after each compile blocker is removed:
an earlier passing sibling test cannot resolve a different sanitizer report.
Review platform startup resource transfer independently of later IPC
authentication: a parent-only handle value is not delegated authority.
Diagnose secret-bearing child startup through a closed nonsecret probe;
code-only stack commands do not prevent debugger command-line disclosure.
Record capability skips with their exact startup reason; a skipped worker
test provides no evidence for its subsequent handshake or shutdown paths.
When a warning repeats across many test targets, inspect whether one shared
support translation unit is linked into each executable and group the reports
by source cause. Also classify successful-run package, action-runtime and
runner-capability diagnostics separately from project compiler warnings; a
successful job can still disclose package debt or incomplete sandbox coverage.
When a diagnostic recurs, compare earlier runs and record every affected lane
under one root-cause entry in `docs/ci/COMPILATION-ERRORS.md`; distinguish
compile/link failures from CTest failures and output-path/package assertions.
For component-consumer or package-install failures, inspect the exact-run
uploaded install/package artifact before changing install manifests.
For package errors in generated maintainer scripts, download the artifact for
that exact run and inspect the generated control archive before changing
packaging hooks; related regular/static package trees can have different
scripts and helper expansions.

A diagnostic's configured command file is not evidence that it executed.
Require a nonsecret arming marker before trusting missing exception/event
output, and keep initialization-status attribution open when it is absent.
Resolve standalone dependency probes through the build's actual classpath;
cache presence and a successful app build do not identify the probe version.

### Tracking states

For status-only worker exits, an exception-only debugger script may collect
no stack. Distinguish observed exit status from a raised exception and retain
the exact image hash. Add termination tracing only to an authority-free probe;
never follow credential-bearing worker command lines or infer a sandbox cause
from low peak-memory counters.


Maintain `AGENTS.md`, `TODO.md`, `ROADMAP.md` and `PROGRESS.md` as work
progresses. Use the base vocabulary declared at the top of `TODO.md`:
`Pending`, `In progress`, `Blocked`, `Implemented / static`,
`Partially implemented / static`, `Pending CI compilation`, `Pending CI tests`,
`CI failure`, `Correction pending`, `Validated by CI` and `Dropped (reason)`.
Qualify a row only when necessary (for example `Historical evidence` or
`Prepared / not executed`).

Never describe a change as compiled, tested or validated until the relevant
manual CI run has passed. Keep regression tasks open while verification is
pending.

### Subagent coordination

When creating a subagent, pass `AGENTS.md` and the assignment policy
explicitly, including its disjoint write scope, static-only limits and
return format. The coordinator and every subagent MUST follow
`## Sequential prompt execution and subagent coordination`; operational
procedures and scenario checklists are in the `openi2pd-agent-coordination`
skill. Subagents MUST NOT independently build, run tests, commit, push or
edit shared tracking files; the coordinator integrates every verified result
and tracks integration risks.

## Hard rules

- Do not create commits, pushes, tags or releases unless the user has
  explicitly authorized the coordinator for that operation. Subagents never
  create commits, pushes, tags or releases.
- Only the coordinator MAY create worktrees or temporary commits, and only
  after explicit user authorization for that operation; subagents MUST NOT
  create worktrees, temporary commits, commits, pushes, tags or releases.
- Use the configured Git identity and signing configuration. Never add
  agent authorship, co-authorship, generated-by or co-author trailers to
  commits, tags, notes or release metadata.
- Preserve and inspect historical GitHub Actions evidence with read-only
  `gh`; never dispatch, rerun, cancel or mutate remote state without
  explicit authorization.
- Do not overwrite existing modifications. Inspect `git status` and `git diff`
  before editing.
- Do not edit files outside the assigned scope.
- Do not modify `TODO.md`, `ROADMAP.md` or `PROGRESS.md` unless the coordinator
  explicitly assigns a tracking update; subagents report proposed rows to the
  coordinator.
- Do not reintroduce GNU make, the HTTP admin console, web assets, submodules
  or hidden downloads.
- Keep every CI workflow manual-only (`workflow_dispatch` entry workflows and
  dedicated `reusable-*.yml` `workflow_call` workflows called only by them),
  including the
  maintenance gate defined above. No other trigger is allowed.
- Preserve copyright, license, SPDX, NOTICE and upstream provenance.
- Do not weaken `pledge`/`unveil`, cryptographic checks, signature/AEAD
  verification or untrusted-input limits.
- Provider failure must abort the randomness-dependent operation. Never
  substitute clocks or counters for unavailable provider output, and keep
  publication blocked after failure. Zero remains a valid random seed;
  readiness must not be inferred from a nonzero value.
- Never log, format, echo or retain passwords, private keys, seeds, tokens or
  complete credential-bearing protocol operands. Log only the operation and a
  non-secret outcome; add a regression whenever a secret crosses a parser.
- Every asynchronous callback must carry explicit lifetime authority. Raw `this` is forbidden
  when cancellation, shutdown or owner removal can precede
  completion; use weak/shared ownership plus stopped/generation checks and
  make restart semantics explicit. Stop must close every accepted/pending
  resource and share an admission barrier with handler publication; a stopped
  event loop is not a drained callback queue.
- Network and local-control services must bound concurrent connections,
  queued state and authentication artifacts. Handshakes, headers, bodies and
  writes require cancellable deadlines; never perform a blocking read on an event-loop thread.
- Authenticate IPC records before generating refusal replies or consuming
  peer violation budgets. Nested refusal writes share the receive operation's
  absolute deadline; rejecting a frame must not create a fresh wait budget.
- Translate trusted presentation labels or closed status vocabularies, never
  arbitrary rendered rows, user operands or remote diagnostics. Treat format
  operands as data and preserve their ordered native printf types.
- Security-sensitive files must be created or replaced through one validated,
  no-follow/atomic operation with private permissions. Never chmod a pathname and reopen it for secret output.
- Do not change I2P wire formats or persisted formats without a specification
  reference and migration.
- Static analysis is not dynamic validation. State clearly what was not run.

## Coordinator / ownership

| Area | Owner | Typical files |
|---|---|---|
| Architecture/CMake integration | coordinator | `build/CMakeLists.txt`, `daemon/Daemon.*` |
| C++23 core | C++23 subagent | `libi2pd/**`, `libi2pd_client/**` |
| Security parsers | Security subagent | protocol parsers, crypto |
| IPC/privilege separation | IPC subagent | `privsep/**`, `daemon/UnixDaemon.cpp` |
| OpenBSD | OpenBSD subagent | `daemon/UnixDaemon.cpp`, OpenBSD sandbox/service files; `SSU2.cpp` review |
| Linux/Windows IPC | Linux/Windows subagents | `privsep/**`, platform files |
| TUI | TUI subagent | `tui/**`, `TuiProtocol.h`, `daemon/TuiServer*` |
| Torrent engine/API | Torrent subagent | `libi2pd_client/Torrents*` |
| Torrent TUI/IPC | Torrent TUI/IPC subagents | torrent views/commands in `tui/**`, `daemon/TuiServerCommon.*` |
| Perl tooling | Perl subagent | `tools/**`, `android/tools/*.pl`, `tests/interop/*.pl`, Perl tests/docs |
| Tools | Tools subagent | `tools/**` |
| Firewall | Firewall subagent | `tools/firewall.hpp`, `tools/routerinfo.cpp` |
| Android | Android subagent | `android/**` |
| Docs/identity | Documentation/Branding subagents | `docs/**`, metadata |
| Tests | Testing subagent | `tests/**` |
| CI | Coordinator | `.github/workflows/**` |

No two agents edit the same file concurrently. “Typical files” in the table
are non-exclusive: the area owner edits while adjacent owners review. When a
path appears in more than one area, the coordinator MUST assign a single
writing owner for the active prompt and obtain adjacent-owner review rather
than allowing concurrent edits. The following shared interfaces require
coordinator review before integration:
`Log.h`, `RouterContext`, CMake, `tests/CMakeLists.txt`, `TuiProtocol.h`,
`privsep/Protocol.h`, `privsep/TorrentStorage.*`, `privsep/DataStorage.h`,
`libi2pd_client/ClientContext.h`, `libi2pd_client/I2CP.h`,
`libi2pd_client/Torrents.h`, `libi2pd_client/TorrentsState.h`,
`libi2pd_client/TorrentsTunnel.h`, `libi2pd_client/SAM.h`, `libi2pd/Reseed.h`,
`daemon/Daemon.*`,
`daemon/UnixDaemon.cpp`, the Android JNI CMake graph and SAF AIDL,
`libi2pd/Modern.h` and `libi2pd/TransportConnector.h`.

## Workflow

For approved parity proposals, keep the audited initial state in
docs/FEATURE-PARITY.md separate from the implementation status.
Check both caller directions before claiming protocol equivalence.
Track source comparison, fixture origin and CI checkout by distinct
revisions when they differ.

For ownership reviews, distinguish retaining authority from correlation:
an inbound ratchet tagset must retain its session, while the session's pending
reply index borrows that tagset. Exercise teardown as well as successful and
lost-reply matching, and keep final destructors outside correlation mutexes.
For Android forms, capture view/session authority at creation, revoke before
dismissal, and preserve bounded nested forms when replacing dialog plumbing.
Readiness retirement is distinct from handler admission: trace every
completed-stream handoff through the owner's Stop()/ClearHandlers() boundary.
Check-time stale suppression alone is not atomic handler publication.
For token-guarded queued work, review the interval between the token load
and owner use. A shared revocable admission gate may protect a non-owning
owner pointer only when shutdown revokes through that same gate and waits
for admitted access. Keep generation rejection separate from admission,
document lock ordering and exclude synchronous reentrant lifecycle calls.
Review reusable correlation keys independently of owner lifetime. An old
successful completion can survive cancellation and key reuse; require
per-admission authority before mutating or retiring a successor operation.
For packet queues, trace allocation ownership through node creation and wake
publication, not only through the asynchronous receive. Bound an entire
incoming batch against remaining capacity. A fallible wake must not leave
published work without a consumer; preserve prior queue state on failure.
For exception safety, trace the interval between remote handle/transaction
admission and subsequent allocations. Guard the entire transaction, retire
transport authority without allocation during unwind, and preserve the
original exception. Closing a channel does not prove a commit rolled back.
When making a helper return failure, adapt initialization callers as well as
ordinary consumers. Validate size and geometry before treating a caller's
length as authority to read, allocate or clear any output buffer.
Classify sensitive intermediates across their entire lifetime, not from
the final public output. Arithmetic can turn an initially public scalar
into private-key-dependent state before a later operation fails.
Distinguish registered option defaults from explicitly supplied operands.
Informational fast paths must share the full parser's validation; a
second flag grammar must not bypass credential or malformed-input refusal.

At parser boundaries, rejected numeric fields and malformed first tokens
remain arbitrary input. Review complete command buffers, ignored fields
and remote error payloads together; expected public schemas do not make
their rejected operands safe diagnostics.

For timer ownership, trace destruction when the executor never runs again.
A queued callback retaining the service that owns its timer can preserve
the whole destination/executor cycle; cancellation alone does not drain it.
Review weak ownership and stale successful completions across restarts.

When a known API failure recurs, audit whether its source guard ran before
native compilation failed. Keep the guard and its negative controls in an
independent manual lane; a checker hidden behind the blocked build provides
no preventive evidence. Distinguish disposable timer destruction from
reusable timer cancellation and from socket cancellation APIs.
For library-template failures, inspect the instantiated clock and platform
branch before changing call spelling. Relative waits may instantiate the
same broken steady-clock path; preserve the absolute transaction deadline
with a reviewed portable primitive instead of switching to wall time.

Backpressure fixtures must establish actual queue saturation and control
when the peer resumes draining. Per-record sleeps cannot prove writable
readiness or success within a production deadline. Join borrowing threads
and reap fixture children before asserting the final failure outcomes.

Fault-injection provenance must survive permitted exception copies. Compare a
closed exception type and immutable correlation payload, with no-throw and
unrelated-exception controls; exception_ptr identity is not that contract.
After a consuming-packet correction, trace the enclosing dispatcher and its
saved registry as separate owners. A corrected stream consumer cannot revoke
raw aliases retained by an outer pre-admission map. Review allocation, drain,
expiry and restart ownership together, including reuse of the same wire key.
For packet consumption, detach the old owning node before calling a consumer
that may publish into another container and then throw. Snapshot any flags
needed after transfer before relinquishing ownership. Memory reclamation does
not imply rollback of protocol state or already-submitted transport effects.

Publication reviews must inspect the staged snapshot as well as the worktree.
Worktree consistency checks can see uncommitted dependencies and do not prove
that a partial commit is self-contained. Preserve executable modes when
staging projected file content, and pair new script inventories and consumers
with every referenced helper. Keep temporary index projections outside the
repository and leave the working files intact.
Review untracked text after selective staging too: a worktree-only diff does
not inspect its whitespace, modes or accidental generated content.

1. Read `TODO.md`, `ROADMAP.md`, `PROGRESS.md`, the applicable
   `AGENTS.md`/`SKILL.md` instructions and relevant technical reports.
   Within the active prompt and its coordination plan, launch at least one
   read-only reconnaissance subagent before editing non-trivial work when
   subagents are available.
2. Inspect the real code and current diff.
3. Implement only the assigned task; keep diffs reviewable.
4. Add or update tests when the component has a test target.
5. Run only static checks that do not invoke a compiler or test runner
   (`git diff --check`, text/XML/JSON parsing, source inspection).
6. Report:
   - task IDs addressed;
   - files changed;
   - technical decisions;
   - unresolved findings;
   - tests prepared but not run;
   - dynamic validations required.
7. Do not mark a task validated unless the relevant manual CI run executed and
   passed. Local static review is not dynamic validation.

## Agent Skills

Specialized procedures are stored under `.agents/skills/<name>/SKILL.md` in
the open Agent Skills layout. Each skill has unique single-line YAML
frontmatter: `name` matches its directory and `description` starts with
`Use when`, stays within 300 characters and states its exclusion boundary.
Longer file maps, review matrices and reconnaissance prompts live in the
skill's `references/` directory.

Every `SKILL.md` keeps the sections enforced by
`tests/check-agent-skills.cmake`: `Activate when`, `Inspect first`,
`Reference sources`, `Reconnaissance`, `Parallel implementation`,
`Conventions`, `Known issues and decisions`, `Do not`, `Prepare for CI`,
`Maintenance & Continuous Learning`, `Tracking` and `References`. The README inventory, `expected_skills` and
skill directory names must move together. UI translation work uses the
`openi2pd-i18n` skill; protocol/wire text remains English.

Discover skills by reading `.agents/skills/README.md` and then only the
skills relevant to the task. Combine a subsystem skill with a second skill
when a change crosses boundaries, but do not load every skill for every
task. Use `openi2pd-agent-coordination` for significant multi-step or
delegated work; it provides operational procedures and scenario handling for
the normative policy in `## Sequential prompt execution and subagent
coordination`. `AGENTS.md` remains the source of permanent policy; skills add
procedures and must not override this file. Do not duplicate normative policy
in a skill or reference: link the single `AGENTS.md` owner and keep only the
subsystem procedure, file map, invariant or review step. If a rule changes,
update the one owner and remove the stale copies in the same increment.

Skills are maintained with the code. When a component, path, test or policy
changes, update the owning skill and its references. Keep shared-interface
changes under coordinator review. A subagent that identifies a needed
tracking change reports it to the coordinator; the coordinator owns
concurrent edits to `TODO.md`, `ROADMAP.md` and `PROGRESS.md`.

## Continuous Agent & Skills Maintenance

Agent instructions and skills are living repository artifacts.

Every repository modification MUST include an agent/skills synchronization step.

Before completing any task, inspect the applicable AGENTS.md and SKILL.md files, update the affected instructions, and validate their consistency with the implementation.

A code change without the corresponding agent knowledge maintenance is considered incomplete.

Never claim completion when the synchronization step has been skipped or has failed.

This rule applies to every repository change: source, tests, configuration,
dependencies, documentation, workflows, packaging, architecture and agent
knowledge itself. Perform one complete synchronization review at task end;
repeat it only when that review finds an error that is corrected.

1. Inspect the root `AGENTS.md`, every more-specific `AGENTS.md` on affected
   paths, `.agents/skills/README.md`, and the relevant `SKILL.md` files. Also
   identify applicable `.agent.md`, `.github/agents/`, `.github/skills/`,
   `.claude/skills/`, `.cursor/rules/`, Copilot and other tool instruction
   files present in the repository.
2. Select skills from their responsibilities and file maps. Review adjacent
   skills when APIs, build graph, CI, platform behavior, security or packaging
   crosses ownership boundaries; do not read unrelated skills merely to claim
   coverage.
3. Every repository change must include a meaningful, reusable update to at
   least one applicable instruction or skill file. Update existing knowledge
   when behavior, paths, assumptions, commands or validation procedures
   change. Create a skill only when a durable distinct procedure has no
   suitable owner; update its README inventory and static contract together.
   Never add cosmetic edits, timestamps or empty changes to satisfy this rule.
4. Keep specialized agents synchronized with their skills and this root
   policy. Every `.agent.md` must include `Post-Change Knowledge
   Synchronization`; every skill must include `Maintenance & Continuous
   Learning` and link back to this policy. Skills add their domain procedure
   without copying the full normative policy.
5. Remove obsolete or duplicated instructions, validate local references, and
   update examples and validation commands affected by the implementation. If
   an update cannot be made, document why and report the task incomplete.
6. Run `perl scripts/validate-agent-knowledge.pl --scope worktree` (or
   `--scope range --base BASE_SHA --head HEAD_SHA` when reviewing a branch)
   and the owning compile-free checks. The
   checker verifies structure and substantive text changes, not semantic
   relevance; explain in the final report why the update helps future work.
7. Report agents and skills reviewed, instruction files changed, reusable
   knowledge added/corrected, checks run and synchronization status in the
   final `Agent & Skills Synchronization` section.

The `agent-maintenance.yml` gate is also manual-only and runs the compile-free
agent/skill synchronization checks on demand. Build, test, packaging and
release validation stay manual-only: `workflow_dispatch` entry workflows may
call dedicated `reusable-*.yml` workflows, but automatic triggers remain
forbidden. This does not change branch protection settings.

### Shared Agent Knowledge Validation Contract

Use `perl scripts/validate-agent-knowledge.pl --scope worktree` for local
compile-free consistency checks. Prepare the contract suite with
`prove -v tests/agent_knowledge_validator/test_validator.t`; execution belongs
to CI under the static-only local policy. The validator requires Perl 5.16+
and Git, uses only core modules, and publishes contract version `1.0.0`. All
adopting repositories share the same CLI, AK001-AK006 identifiers, output
schema, and exit codes (`0` pass, `1` policy failure, `2` execution/configuration
error). For a branch review, pass both revisions with
`--scope range --base BASE_REF --head HEAD_REF`; compare from their merge base.

Read [Agent Knowledge Validation Contract](docs/agent-knowledge-validation.md)
for the complete rules, JSON schema, optional repository configuration,
warning semantics, and extension process. AK004 and AK006 can require human
review; their warnings do not prove or disprove semantic correctness. Keep the
Perl implementation and black-box Test::More suite synchronized across
adopting repositories; the former Python implementation is historical
provenance, not a runtime compatibility shim. Preserve the shared observable
contract rather than byte identity with a different language implementation.
Repository-specific requirements belong in the documented TOML
configuration or a stable `AKX...` extension, never in a private fork of the
shared rules. The manual GitHub workflow runs the same tests and worktree command;
it does not edit files or require secrets.

### Mandatory Definition of Done

- [ ] Repository changes implemented.
- [ ] Relevant agent instructions reviewed.
- [ ] Relevant skills reviewed.
- [ ] Affected AGENTS.md / SKILL.md files updated.
- [ ] Obsolete knowledge removed.
- [ ] New reusable knowledge incorporated.
- [ ] Agent and skill references validated.
- [ ] Automated maintenance checks passed.
- [ ] Final synchronization status reported.

If any item fails, correct it or explicitly declare the task incomplete and
state the limitation. Never present structural checks as proof of semantic
relevance.

This policy governs edits to AGENTS.md, agent definitions, skills and the
maintenance policy itself. After such edits, inspect the complete policy,
agent/skill contracts, references, discovery index and workflow guard once.

### Security, tracking and source-documentation details

1. Identify which statements in `AGENTS.md`, the owning `SKILL.md`/references,
   technical documentation, tests and workflows the change may invalidate.
2. Re-read the affected files and compare them with the real code, paths,
   APIs, status and limitations.
3. Update them when the change introduced reusable knowledge, a decision, a
   new limitation, a corrected procedure or a stale reference.
4. Add a `Known issues and decisions` entry to the owning skill when a
   non-obvious choice, previously investigated error, platform limit or
   pending validation should survive the session.
5. Update `TODO.md`, `ROADMAP.md` and/or `PROGRESS.md` using the declared status
   vocabulary. Keep the detailed chronology in `PROGRESS.md` and link technical
   references instead of turning a skill into a changelog.
6. Run only compile-free consistency checks (`git diff --check`, source/link
   inspection, the static CMake contracts and text parsing) and record that
   dynamic validation remains pending.
7. Remove duplication: a skill must not restate a normative `AGENTS.md` rule,
   a service/packaging value owned by another skill or a generated list. Link
   the owner and keep the procedure that this subsystem adds. A relevant
   change is not complete until this review and the substantive instruction
   update are recorded in the task report; the update may be an AGENTS file,
   agent definition or relevant skill rather than a skill specifically.

Security fixes additionally require a negative compile-free contract or a
focused regression that pins secret redaction, lifetime ownership, bounds and
failure behavior. A size cap alone does not mitigate slow clients: inspect the
executor for blocking calls, deadlines and admission quotas.

### Authorized formatting and lint review

After a formatting-related CI failure, inspect direct source needles, regex
extractors and mutation fixtures across all affected languages. Every negative
fixture must prove that its intended mutation occurred. Parse a closed literal
grammar when commands are wrapped; do not evaluate workflow expressions or
normalize quoted data to make a source contract pass.

Formatting and static lint do not authorize compilation or test execution.
Use checked-in language configurations, inventory maintained tracked inputs,
exclude generated/vendor files, preserve modes and keep backup reports outside
the tree. Index projections must record a symlink target with readlink,
not the referenced file contents; check mode 120000 entries separately.
Compare formatting against the pre-format working copy so prior
functional changes remain intact. Review string-based source contracts after
formatting; formatter success cannot certify their semantic assertions.

## Source documentation policy

- New code must include documentation appropriate to its complexity and
  audience. Public APIs must state their contracts, including ownership,
  lifetime, preconditions, failures and synchronization when relevant.
- Explain security decisions and the invariants enforced at trust boundaries;
  describe current guarantees and track unfinished protections separately.
- Update affected comments whenever implementation or interfaces change.
  Do not retain comments that contradict the code or claim unverified behavior.
- Scope each guarantee to its enforcing boundary. Distinguish a validating
  factory from a public constructor, stale-result suppression from canceled
  side effects, and service hardening from per-worker resource isolation.
- Analyze the implementation before documenting it. Write comments for human
  maintainers in technical American English, using ASCII by default. Keep
  comment lines at or below 72 characters unless the source format or tool
  imposes a documented exception. Explain intent, contracts and non-obvious
  constraints rather than restating instructions. Use Doxygen for public C++
  interfaces, Javadoc for relevant Java interfaces, idiomatic Perl comments/
  POD and POSIX shell comments as appropriate; avoid trivial or generated
  boilerplate.
- Correct or remove stale, ambiguous, duplicated or misleading comments.
  Functional changes require review of nearby comments and public API docs;
  documentation-only passes must not change executable statements or
  configuration values.
- When reflowing C-style or Doxygen blocks, preserve one opening delimiter
  and the matching closing delimiter; continuation lines use `*`, not a new
  `/*` opener.
- Wrap comment prose at natural phrase boundaries and separate distinct
  ideas with blank comment lines. Count indentation and comment prefixes
  toward the 72-character limit; avoid isolated final words. Preserve
  Doxygen tags, Javadoc inline markup and literal examples when reflowing.
- Documentation generation and validation run only in manual CI. Document
  source-level findings and retain pending CI states until that revision passes.
  The language-specific checklist and the current `source_docs` lane live in
  `docs/source-documentation.md`; a malformed Doxygen block, a `@param` that
  does not match the declaration or a generated-doc warning is a source defect,
  not a cosmetic issue.
- A documentation-only pass verifies that every added/removed code line is a
  comment or POD/prose, runs the owning compile-free checkers and records any
  code/comment mismatch as a `TODO.md` finding. Fix code only for a clear,
  bounded defect; do not smuggle functional changes into a comment pass.

The review and a meaningful instruction/skill update are mandatory. Do not
generate cosmetic changes when the existing knowledge is still correct: add
new reusable knowledge, correct a stale assumption, or document a changed
procedure instead. If a new reusable procedure has
no equivalent skill, propose a new skill with valid Agent Skills metadata and
update the README inventory and `tests/check-agent-skills.cmake` together.
Never introduce an automatic mechanism that rewrites agent instructions
without an agent's explicit review. Subagents report proposed AGENTS/skill and
tracking changes to the coordinator; the coordinator owns those shared edits.

`tests/check-agent-skills.cmake` and
`tests/check-language-modernization.cmake` pin required sections and exact
policy/seam phrases. A documentation edit must update the owning checker in
the same change when it intentionally changes a pinned contract.

## Visual identity

- The official identity is **openi2pd** with the supplied geometric node/tunnel
  mark. Do not redesign it, replace it with the old i2pd/PurpleI2P artwork, or
  invent a new brand.
- `assets/branding/colors.md` is the single color source. Use semantic tokens,
  not arbitrary brand hex values, in Android, TUI, docs and packaging.
- SVG masters must stay real vector geometry: no embedded PNG, no runtime font
  dependency, and no automatic pixel-to-thousands-of-polygons tracing.
- `assets/branding/logo-original.png` is the supplied reference and must not be
  modified. Preserve copyright, license, attribution and technical identifiers.
- Keep protocol names, binary names, configuration/data paths and persistence
  formats unchanged unless a separate migration task is approved.

## Licensing

- First-party source, configuration and script headers use the short
  `See the LICENSE file at the top of the project tree...` reference. Do not
  reintroduce duplicated project copyright/SPDX boilerplate; the legal terms
  live in `LICENSE` and provenance remains in repository history.
- Imported documentation is BSD-3-Clause under the terms in `LICENSE` and
  `docs/LICENSE`;
  fork-authored documentation uses the same BSD-3-Clause terms. Documentation
  SPDX declarations must agree with that license. `NOTICE` records the
  inventory and must be installed with the documentation.
  Third-party files retain their own notices; do not relicense Apache-2.0,
  BSL-1.0, Windows SDK, OpenBSD ports or imported components.
- Preserve `LICENSE`, `NOTICE`, third-party license text and upstream
  provenance.

## Modern language utilization policy

Demonstrating modern C++23 and Java 25 is an explicit project objective, not
only a compatibility requirement. Prefer modern language facilities and
well-scoped object-oriented/generic abstractions even when an existing
procedural implementation already works and no performance gain can be
measured. Do not reject an abstraction solely because it adds lines, and do not
preserve an older style only because it is familiar.

Use the following deliberately, with contracts, ownership and tests:

- C++: RAII and move semantics, explicit smart-pointer ownership,
  `constexpr`/`consteval`/`constinit`, concepts/constraints, variadic templates
  and folds, structured bindings, `std::optional`/`variant`/`any`/`expected`
  (including the portable `i2p::expected` shim), `span`/`string_view`, ranges
  and views, generic lambdas/deducing `this`, three-way comparison, `chrono`,
  `jthread`/stop tokens, and `source_location`/attributes where supported.
- Java/Android: records, sealed interfaces/classes, exhaustive pattern
  matching and switch expressions, text blocks, lambdas/method references,
  functional interfaces, generics, streams/collectors, `Optional`, modern
  collection APIs, and modern concurrency only where the Android API level
  and desugaring provide it.
- OOP: abstract interfaces and dynamic/static polymorphism, composition,
  nested types, special constructors/destructors, operators, templates/CRTP,
  type erasure, factories and Strategy/Observer/State patterns when they have
  a clear contract. Do not turn every function into a class.

Availability is part of correctness. The supported floors are GCC 13, Clang
17, MSVC 19.35, OpenBSD base libc++/LibreSSL and Android minSdk 29 with source
level 25. `std::format`/`std::print`, `std::mdspan`, `<stacktrace>`,
`<generator>`, `<flat_map>`, coroutines, executors and modules are not assumed
unless a compile probe and the manual CI matrix actually provide them. Java 25
virtual threads, scoped values and structured concurrency remain guarded
library APIs on Android; source-language features do not make them available.
Never present an experimental or unavailable feature as functional and never
lower the C++ or Java language level silently.
For shared-owner publication, reuse the capability-selected AtomicSharedPtr
wrapper rather than assuming atomic<shared_ptr> from C++23 mode. Exercise its
explicit mutex backend without changing feature macros across translation
units; owner retirement must not run reentrant destructors under its lock.

Preserve wire/persisted compatibility, anonymity, cryptographic guarantees,
privilege separation, OpenBSD/LibreSSL and OpenSSL 4.x support. Refactors may
temporarily break internal interfaces; final validation is deferred to manual
CI. Update the feature matrix in `docs/cpp23-migration.md` and
`docs/android-java25.md` when a facility is adopted or rejected.

## Persistent project constraints

- Native code is C++23; CMake is primary and the root Makefile is a POSIX
  front-end using Ninja. GNU make must not be reintroduced.
- Android source/target is Java 25; a build JDK is not a runtime and no JDK may
  be bundled in the APK. Material Design 3/Views/Java is preferred; no
  Kotlin/Compose migration was requested. Java 25 source features do not imply
  that JDK 25 library APIs exist on API 29+.
- The torrent console is native ncursesw on POSIX and a Win32 console/VT
  backend over a local named pipe on Windows. No HTML/CSS/JS console,
  Node/V8/QuickJS, browser bridge or cleartext torrent path.
- Functional-parity reviews compare the pinned official Java source and
  applicable specifications against the complete native/TUI/Android paths.
  Record exact source revisions and distinguish static source comparison from
  dynamic interoperability; preserve the native UI and typed control boundary.
- General-purpose auxiliary scripting uses Perl, including the shared
  agent-knowledge validator and its black-box Test::More contract suite.
  Native Shell remains appropriate for portable command orchestration.
  Reject maintained Python sources, shebangs and embedded execution;
  historical provenance and third-party tool language descriptions do not
  authorize a runtime dependency. No CPAN/runtime downloads.
  Perl ownership includes `tools/**` (including `tools/scripts/*.pl` and
  `i2pdctl`), `scripts/*.pl`, `scripts/lib/**`, `android/tools/*.pl`,
  `i18n/*.pl`, `tests/interop/*.pl`, `tests/agent_knowledge_validator/*.t` and
  their tests/docs.
- Shell, Make recipes and executable configuration must invoke Perl files,
  not interpreter source operands, stdin programs or heredoc code. Prefer
  native Shell for simple operations. Keep Make recipes declarative and
  delegate control flow to source-controlled helpers without eval; preserve
  prerequisite ordering, overrides and framework-specific install authority.
  File-based syntax checks are distinct from inline source execution.
- Build, test, packaging, release-validation and maintenance workflows are
  manual-only (`workflow_dispatch`, plus `workflow_call` only in dedicated
  reusable workflows invoked by manual workflows). Actions are SHA-pinned and
  checkout credentials are not persisted.
- OpenBSD is first-class; do not weaken pledge/unveil or LibreSSL support.
  Supported crypto floors are OpenSSL 3.0.2–4.0.x and LibreSSL 4.0+ with
  `TLS_method()`; do not reintroduce removed pre-4.0 APIs.
- User-facing UI text ships in English, Spanish, Russian and Simplified
  Chinese (`zh-Hans`); English is the source catalog and fallback. Documentation,
  code comments and agent prose remain English unless a separate documentation
  translation is approved. Protocol keys, configuration keys, IPC verbs and
  payload fields, persisted formats, log/JNI status tokens and other internal
  identifiers are never translated. Traditional Chinese is an optional
  `zh-Hant` variant only with verified translations; never present Simplified
  text as Traditional. Documentation is Markdown/MkDocs-compatible; no HTML
  pages, JavaScript or web assets.
- Do not claim full privilege separation until network/router/verifier
  workers, complete storage authority and negative capability tests exist and
  pass. The log worker has historical Linux runtime evidence; the opt-in
  payload-storage, router-storage and Android SAF broker boundaries are
  implemented statically and remain pending CI/device validation.
- Keep documented resource bounds unless a threat-model and migration update
  approves a change: 64 KiB IPC frames/8 KiB text, 1 MiB HTTP proxy headers,
  8 MiB torrent metadata with 16 KiB chunks, and the 8192-record log queue.
- Preserve copyright, license, NOTICE, third-party attribution and upstream
  provenance; do not reintroduce duplicated project SPDX boilerplate.

## Work inventory before the 2026-10-22 publication review

The historical pre-rewrite baseline was `800c8627` (native Windows TUI/IPC).
The publication review started at `284544a5`, the committed string-safety
increment. The then-uncommitted increments were the 2026-10-21 functional/upstream and OpenSSL
4/C++23 continuations plus the 2026-10-22 service, packaging and
modern-language continuations described below. Pre-rewrite hashes in the
historical sections may not resolve in this clone.

The 2026-10-22 publication review organizes this inventory into signed,
subsystem-focused commits under explicit user authorization. References below
to the uncommitted tree describe the pre-publication state; committing or
pushing these changes supplies no compilation or test evidence. Check Git
history and status for the current publication state.

The published baseline includes parallel OpenBSD/logging hardening, atomic TUI
status reads, RouterInfo/SSU2 bounds fixes, bounded Torrents RPC waits, C++23
ownership modernization, the memory/concurrency audit (SSU2/RouterInfo,
crypto/reseed, BitTorrent, IPC/privsep/JNI and daemon lifecycle),
dependency-floor cleanup, the C++23 ownership/RAII continuation
(Kademlia/Garlic/Reseed, daemon descriptors/OpenSSL, client owners, span tools
and signature scopes), and the native init-service/Debian packaging
modernization (systemd, GNU Shepherd, OpenRC, runit, s6/s6-rc, SysVinit,
CMake `Service` selection and Debian `i2pd`/`i2pd-tui`). The earlier Java
2.13.0 static-interoperability passes are historical evidence, not the current
comparison target; the target is 2.14.1 as pinned below.

Current changes are pending manual CI compilation and tests; no service
manager, Debian package, lintian, autopkgtest, init-script or daemon lifecycle
run exists. No validating dynamic run exists for the current uncommitted tree.
The five workflows dispatched against published `main@284544a5` failed at the
published `libi2pd/Transports.cpp:693` parse error; those results do not
validate these local changes. Agents must not revert or overwrite them.

The 2026-10-22 service continuation additionally makes daemon initialisation
failure exit nonzero, aligns the systemd/OpenRC/runit/s6/Shepherd/SysV stop
budgets with the daemon drain, adds s6 `down-signal`/`timeout-kill`, installs
systemd sysusers/tmpfiles policy, uses foreground OpenBSD rc.subr supervision,
and checks exact CMake install modes. `tests/check-services.cmake` and the
manual packaging workflow are extended, but no manager start, package build,
`s6-rc-compile`, Shepherd load or sandbox run has been performed. Do not claim
these service definitions validated.

The 2026-10-22 packaging continuation splits the TUI and its desktop assets into
the CMake `Tui` component, adds the missing tools/documentation licence
notices, preserves administrator directory modes on Debian upgrade, applies
dpkg-buildflags hardening, corrects DEP-5/lintian/uscan metadata, and adds a
merge-ready OpenBSD port template with rc.d/PLIST/sample policy. The manual
packaging workflow now prepares installed-unit, manifest, conffile-preserving
reinstall, autopkgtest and remove/purge checks. No local Debian build, lintian,
autopkgtest, RPM/static package, OpenBSD port/`pkg_add` or CMake install has
been run. Five manual workflows were dispatched against the published
`main@284544a5`; all completed build jobs except interop and service contracts
failed at the published `libi2pd/Transports.cpp:693` parse error. Those results
do not validate the local uncommitted tree; do not claim package validation.

The 2026-10-22 modern-language continuation adds the permanent policy above
and source-level C++23/Java 25/OOP refactors: `std::jthread`/stop-token X25519
and TUI-IPC ownership, an outbound `ITransportConnector` Strategy, a
compile-time Identity signing-key registry, a range-based logger level table,
sealed `RouterCommand` records with exhaustive service dispatch and a typed
`LogLevel` enum. Prepared tests are `test-modern`, `test-transport-connector`,
`RouterCommandTest` and `LogFilterTest`, plus the compile-free
`language-modernization-static` check. Everything is implemented by static
analysis only; no compiler, CTest, Gradle/JNI, sanitizer, device,
OpenBSD/Windows or live-peer validation exists for this increment.

The 2026-10-22 internationalization continuation adds English, Spanish,
Russian and Simplified Chinese UI catalogs. Native `I18N.cpp` is process-local,
selects `--lang`/configuration/environment with English fallback, links the TUI
to `libi2pdlang`, pins `LC_NUMERIC=C` and uses column-aware TUI truncation.
Android ships `values`, `values-es`, `values-ru` and `values-zh-rCN` with
positional-placeholder parity, per-app `AppCompatDelegate` selection and the
`check-android-locales.pl` guard. Traditional Chinese is not claimed; unknown
and `zh-TW` tags fall back to English. `openi2pd-i18n` was the 17th skill
added; `openi2pd-release` is the 18th skill.
Static only: no compiler, CTest, Gradle, AAPT2, Lint, terminal or device run
exists.

## I2PSnark continuation ownership/state (2026-10-19)

The historical checkout at that increment was `c8f2eba1`, initially clean.
The older baseline description above is historical. Current torrent/native
Android changes are implemented by static analysis only, pending CI compilation
and pending CI tests. Task inventory: SNARK-001..SNARK-010 in TODO; functional
and protocol matrices: `docs/torrent/snark-compatibility.md`.

The native disk creator, persisted file priorities and opt-in negotiated
`ut_comment` exchange are now implemented by static analysis. Keep consent,
private-swarm suppression, rate limits, empty bencode fields and original info
bytes intact. TUI and Android controls exist; do not repeat this work based on
older matrix descriptions. Advanced creation uses automatic/explicit piece
length, privacy, tracker tiers, cancellation and progress.

The real payload storage worker is opt-in (`isolatedstorage=true`) on
Linux and fails closed if requested isolation is unavailable. Root FD,
read-only/writable numeric handles and bounded single-flight IPC are the
capability boundary. Parent metadata/allocation/promotion and router writes
remain; Windows backend and network/session/verifier processes are pending.
OpenBSD supervision and Android SAF payload integration are described below. Do not describe this as global privilege separation.

SAF document/tree creation exports native v1 metainfo with bounded incremental
hashing. URI-backed payload downloads/seeding now use the common backend;
broker/process recovery and provider fixtures now exist statically;
end-to-end device validation remains pending. Preserve URI authority instead of manufacturing filesystem
paths. Full local state schema and storage worker boundaries are documented
in `docs/torrent/local-state.md` and `docs/torrent/storage-worker.md`.

That continuation started from clean `0cf32519`; its changes remained local
and pending CI compilation/tests. Preserve the user-requested descriptive
license-reference headers and all existing notices/provenance. The reference
excerpts outside this repository are not a complete verified clone. No task is
validated without its corresponding manual CI pass.

## Selective upstream openssl integration (2026-10-19/20)

The review covers `PurpleI2P/i2pd:openssl` through
`de32c8c3f580c2c43ca09154ecfe6a20db80d19f` for commits dated 18–20 October
2026 UTC. The exact disposition, timezone/merge rules, omissions and rationale
are in `docs/upstream-sync.md`; task tracking is `UPSTREAM-001..UPSTREAM-005`
in `TODO.md`. The fork keeps its C++23, privilege-separation, native
TUI/Android, CMake and release identity.

The implemented corrections are the explicit SSU2 PathChallenge state guard,
the I2PTunnel response/IRC `view()` and header-compaction fixes, the NetDb
0.9.57 general floor with the 0.9.62 high-bandwidth floor retained, the torrent
stopped/removed persistence guards, the Intel AMT reserved-port table and
regression, the reseed sample wording without weakening fail-closed
verification, and the guarded RPM Boost branches. The browser-console
commit, upstream 3.0.0 release metadata and obsolete GNU make/Jammy packaging
are intentionally omitted. All changes are static-only pending manual CI
compilation and tests; no build, CTest, sanitizer, package or live-peer evidence
exists for this increment.

## Native payload continuation (2026-10-20)

The historical checkout for that increment was `0cf32519`; existing
uncommitted changes were preserved. The native payload abstraction now connects
Android SAF document read/write and seeding through a non-exported
separate-process AIDL/JNI broker.
Persisted grants key tunnel+infohash; final-name document IO skips POSIX payload
allocation/promotion. Startup rehashes provider pieces. No URI-to-path fallback
or unlimited staging is allowed. Unsupported seek fails explicitly. Binder
death/timeout now retires the old process and recovers through generation-fenced
rebind; cancellation and fault-provider fixtures are implemented statically. Earlier SAF-export-only statements
above describe the previous increment.

OpenBSD storage startup formerly used a pre-pledge root-authorized broker. It
is now disabled because replacing a worker required the forbidden `exec`
promise. See the later reservation policy for isolated torrent storage.
Never send a directory FD after pledge. No policy grants exec or error.

Pending writes are withheld from HAVE/bitfield/serving/promotion; failed writes
invalidate the piece. Isolated native allocation is delegated. Parent router/DHT persistence and network/core/verifier split remain pending;
this is not global privilege separation. New tests are prepared, not executed.
All this increment is implemented by static analysis, pending CI compilation
and pending CI tests. First-party headers use only the short LICENSE reference.

## Binder recovery and narrowed persistence authority

SAF client IDs now remain local across broker generations; URI/path/length/mode
are immutable authority. Rebinding requires actual death of an old writer;
stale callbacks/results cannot authorize another tree. Cancel/retire is oneway
and independent of IO locks, with CancellationSignal plus bounded process
retirement for ignored cancellation. Do not automatically replay ambiguous
writes. Cleanup of stale handles must not wait/rebind once per file.

Native isolated mode delegates promotion, exact-file deletion, empty-directory
removal and atomic metainfo/resume/settings replacement to storage workers.
Metadata paths are narrow and capped at 8 MiB with 16 KiB chunks; fixed
staging slots cap crash leftovers. Keep DHT/router persistence,
network/router/verifier processes and global enforcement open. No global
separation claim is justified.

All new recovery/lifecycle/provider tests are prepared but unexecuted; current
changes remain implemented by static analysis, pending CI compilation and tests.

## DHT/router persistence and SAF administrative completion

Isolated tunnels now delegate DHT load/save under the original torrents state
root, preserving 54-byte records and explicit legacy flat filename authority.
RouterContext four fixed-file writes use a transport-independent callback;
privsep.routerstorage initializes the network-denied worker before context.Init.
No installed-writer failure can fall back to core filesystem writes. OpenBSD
workers inherit root at exec and drop new UNIX/fd-reception authority after
bootstrap; do not reintroduce directory SCM_RIGHTS or execpromises.

SAF exact document deletion and metainfo export are now brokered, cancelable
operations. Close cached descriptors before deleting exact capabilities, verify
identity/size and never recursively delete a selected tree. Tests are prepared
only. Global netDb/config/profile/client persistence, networking/router/verifier
process separation and cross-platform completion remain implementation tasks;
never relabel all remaining work as pending tests.

## Current Java comparison reference (updated 2026-12-21)

The comparison target is I2P Java `i2p-2.14.1`, peeled commit
`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` (official annotated tag object
`1e85daffd1d5ab4add91a0fc7af30525dcca2808`, verified by remote ref inspection).
Earlier Java 2.13.0 and 2.14.0 audits, source-line citations and vectors remain historical
evidence; they have not been re-audited or validated against 2.14.1. Never
relabel their provenance. The current-reference check and historical fixture
provenance check use separate external checkouts. NET-026 tracks the 2.14.0
review and evidence migration; no Java checkout/build/test is implied by
verifying remote refs. Do not describe 2.13.0 as the current comparison target.

## Java feature-parity continuation (2026-10-20, historical baseline)

The reference for that earlier pass was `i2p-2.13.0`, commit
`9134f808337b401e8e53c73734c81fab04280c9d`. Seven
read-only recognition passes produced `docs/FEATURE-PARITY.md`. The in-scope
static increment adds SSU2 migration retries, runtime ML-KEM probing, RSA/SU3
verification and a fail-closed reseed default, SAM bounded pipelining/control
grammar, I2CP identity-hash routing keys, case-preserving address-book
normalization, torrent re-verification/tracker/PEX/connection bounds and a
typed daemon-owned TUI admin queue. Android reseed/runtime log-level parity is
implemented statically with service-worker JNI and a static instrumentation
consistency test.

Everything in this increment remains implemented by static analysis only,
pending CI compilation and pending CI tests. No build, CTest, sanitizer,
fuzzer, Java peer, Android device, service, OpenBSD, Windows or live-network
validation exists. Native tunnel/address-book administration, selected-file
promotion, durable queue/bandwidth scheduling, secret-blinded I2CP, Android SAF
recovery and genuine network/router/verifier separation remain implementation
tasks, not test-only work. Do not claim global privilege separation.

## Agent Skills integration status (2026-10-20)

The local `.agents/skills/` collection is implemented by static analysis:
one discovery index and 19 skills (18 subsystem skills plus the
`openi2pd-agent-coordination` coordination skill), each with valid
frontmatter and `references/` checklists. `agent-skills-static` validates the exact directory
inventory against the README, frontmatter/name/description bounds, required
sections including `Known issues and decisions` and `Do not`, `AGENTS.md`
references, reference links, orphan references and LICENSE headers without
executing a skill. Adding, renaming or
removing a skill requires updating `tests/check-agent-skills.cmake`
`expected_skills` and `.agents/skills/README.md`. The permanent policies above
remain authoritative; skills link to them and do not authorize local builds,
tests, workflow dispatches, commits or pushes. Documentation-link, branding and
agent-skills checks are pending manual CI; the collection is not dynamically
validated.

## Client and persistence continuation (2026-10-21)

UPSTREAM-003 and UPSTREAM-004 are implemented by static analysis, pending CI
compilation and pending CI tests. HTTP tunnel connections use the bounded
`I2PTunnelHTTPHeader` seam with independent request/response ownership; the
new test and extended HTTP fuzzer are prepared. Torrent removal tombstones
revoke instance authority, reserve the infohash until serialized cleanup
succeeds and delete native settings in both backends even when retaining
payload. Failed cleanup blocks re-add until daemon restart. Final shutdown
snapshots have a narrow stopping/nonremoved exception to live membership;
their dedicated shutdown regression remains pending.

SEC-015 binds pending address-book lookup nonces to authenticated resolver
identities, caps/ages the registry and rejects wrong-port replies. Prepared
HTTP, address-book and torrent regressions are registered in the existing
manual workflows; no workflow was dispatched. Windows path-check/delete
TOCTOU, direct payload deletion races, broader client lifecycle, full Java
parity and global network/router/verifier separation remain open. No local
build, test or project validator was run. No commit or push is authorized for
this continuation.

## String safety continuation (2026-10-21)

SEC-016 is implemented by static analysis, pending CI compilation and pending
CI tests. First-party C++ sources no longer call `sprintf`, `strcat`, `strcpy`,
`strncpy` or their unbounded variants. `AddressFormat.h` provides bounded
IPv4/IPv6/scope-ID and endpoint formatting; `LogPrint` overloads avoid
Boost.Asio's unsafe scope-ID formatter; `BOOST_ASIO_HAS_SNPRINTF=1` selects
Asio's bounded `snprintf` fallback while project formatting avoids its
remaining `strcat` path. `CopyString` replaces the remaining fixed-buffer
copy, `I18N` uses a checked single-buffer formatter, and SOCKS domain buffers
reject zero-length/overflow input. No `strlcpy`/`strlcat` fallback is added
because the supported platform minima guarantee the selected primitives.

Prepared tests cover address/endpoint scope IDs, small/zero-capacity buffers,
embedded NULs, i18n formatting and SOCKS length limits; `build-system-static`
also rejects the unsafe call family. No local build, test, sanitizer, fuzzer
or project validator was run. These changes are not dynamically validated.

## Functional parity continuation (2026-10-21)

PARITY-009..011 are implemented by static analysis, pending CI compilation and
pending CI tests. Read-only subagents reviewed router/tunnel policy, address
book, client services/proxies, administration/TUI/Android and I2PSnark against
the pinned I2P Java 2.14.0 sources; no Java tree is vendored or executed.

Native address-book list/add/replace/remove is exposed through bounded TUI IPC
and an app-internal Android screen. Only full base64 destinations are accepted;
shared identity files are retained while another name references them, and an
explicitly emptied index survives restart. Subscription editing and
deleted-host tombstones remain open.

I2PSnark force recheck is exposed through `TORRENT-RECHECK`, TUI `V` and an
Android action, requiring a paused complete torrent. Token-bearing
DatabaseStore messages that arrive through a router tunnel are dropped before
DeliveryStatus construction, matching Java's exploratory-tunnel policy.

Prepared regressions: `test-addressbook-admin`, `test-tunnel-dsm-policy`,
`TORRENT-RECHECK` protocol parsing and the Android `TorrentControl` recheck
test. No compiler, CTest, Gradle/device, sanitizer, fuzzer, validator, live
lookup/tracker/peer or workflow dispatch was performed. Tunnel creation/editing,
selected-file promotion, queue/bandwidth policy and live Java 2.14.0/device
validation remain open.

## Upstream openssl continuation (2026-10-21)

UPSTREAM-006 is implemented by static analysis, pending CI compilation and
pending CI tests. The reviewed tip is
`9725b8b227293a796c069ac270fa6b5b47cf9a13`, six commits after the previous
`de32c8c3` mark. Proxy-generated errors use typed 400/431/500/502/504 statuses;
the fork-only 1 MiB header limit maps to 431. Torrent DHT rendezvous
self-announce was adapted with `DHTTorrent::GetPeers()`,
`RoutingTable::IsInOurBucket()`, private/stopped suppression, `MAX_DHT_TORRENTS`,
peer caps and the seed bit. Mixed-case HTTP tunnel headers are pinned by tests.
The RPM release-spec change is partially integrated/obsolete, the merge commit
is merge-only, and Windows web-console packaging is incompatible with the
removed browser UI.

No local compiler, CTest, sanitizer, fuzzer, package, proxy/DHT/peer run,
workflow dispatch, commit or push was performed.

## OpenSSL 4 and C++23 ownership continuation (2026-10-21)

CPP-012..CPP-014 are implemented by static analysis, pending CI compilation and
pending CI tests. CMake reads the selected `opensslv.h`, enforces OpenSSL
3.0.2+/LibreSSL 4.0+, exposes `I2PD_OPENSSL_EXPECT*` guards and runs compile-only
provider/X.509/TLS probes. OpenSSL must satisfy the modern probes; LibreSSL keeps
the small feature-selected fallbacks. Runtime EVP capability checks and
`CanPublishPQ`/`HighestSupportedPQVersion` prevent advertising an unavailable
algorithm or ML-KEM parameter set. `famtool` uses checked EVP signing and no
deprecation suppression; TLS contexts use explicit client/server roles.

The C++23 continuation converts `TunnelConfig` hop ownership, removes the
Garlic shared payload buffer, moves `Piece` storage and the UDP resolver thread
to RAII/atomics, and makes `Families` OpenSSL ownership exception-safe. Address
book index replacement is atomic and bounded; Android recheck/tracker parsers
reject the engine's `0` sentinel. No compiler, CMake configure/build, CTest,
sanitizer, fuzzer, package, Android/Gradle/device, live TLS/PQ or workflow run
was performed. Do not describe these changes as validated.

## Memory-safety audit continuation (2026-10-21)

Static audits covered SSU2/NTCP2, ratchet/Garlic, netDb, torrent, IPC and JNI.
Fixed by static analysis: family-signature fail-open, router garlic and
DeliveryStatus bounds, Garlic clove pointer/length checks, NTCP2 SipHash setup
failure handling, torrent piece/DHT empty-vector bounds, offline-key chaining,
truncated reseed names, HTTP control characters, SAF/JNI pending-exception
ordering, Android start re-entry and TUI/IPC bounds. `SEC-017..SEC-024` are
implemented or partially implemented statically pending CI. `SEC-025`
remains open for SSU2 pool lifetime and address/endpoint races, fragment
byte budgets, RouterInfo
copy-on-write, ratchet/destination crypto-context serialization, datagram
receiver lifetime and residual JNI/IPC teardown contracts. No compiler,
sanitizer, fuzzer, device or workflow validation exists; do not claim these
findings dynamically fixed.

## Concurrency and lifecycle continuation (2026-10-21)

A second static pass covered callbacks/timers, SSU2/NTCP2, netDb, BitTorrent,
IPC workers and JNI. `CONC-001..CONC-004` are implemented by static analysis:
`RunnableService` no longer self-joins, `Transports` has atomic/idempotent
lifecycle and ordered timer/server teardown, `I2PControl` restarts its
io_context, daemon shutdown flags are atomic, tunnel-build decrypt uses
caller-owned Noise state, `Families` uses a shared mutex, and SSU2 has a
terminal latch that rejects late handshake packets. `CONC-005` remains open for
raw `this` torrent callbacks, datagram receiver ownership, RouterInfo/profile
copy-on-write, disk-domain file ownership, SSU2 address/endpoint publication and
Android owner epochs. No compiler, TSan/ASan, device or live-peer validation
exists.

## Build/dependency continuation (2026-10-21)

`BUILD-014..BUILD-017` are implemented by static analysis, pending CI:
POSIX make targets are phony, default to `all`, build before install and
forward `DESTDIR`/`PREFIX`; CMake requires 3.24, rejects Unix Makefiles on
OpenBSD, has Ninja presets in `build/`, complete `Development` install components,
relocatable `configure_package_config_file`/`@PACKAGE_INIT@` package paths,
an explicit `I2PD_TUI_REQUIRED` ncursesw requirement, architecture-independent
systemd units and header-only Boost.JSON/URL modelling. Unused CMake modules
and obsolete RPM ENGINE/old build-dir branches/static-package/Docker dependency
paths were removed or corrected. Manual
CI includes per-component install/consumer validation, an OpenBSD TUI
assertion and instrumented fuzz libraries. No configure/build/package/workflow
dispatch exists; do not claim these changes validated.

## Address-book and I2PSnark parity continuation (2026-10-21)

`PARITY-012..PARITY-014` are implemented or recorded by static analysis,
pending CI compilation and pending CI tests. Deleted-host tombstones are
persisted in bounded `deleted.txt`, matched with an anchored wildcard matcher,
applied to subscription merges, cleared by an explicit add and exposed through
TUI `ADDRESSBOOK-BLOCKED`/`ADMIN ADDRESS-BLOCK|UNBLOCK` and Android
block/unblock dialogs. I2PSnark now preserves bounded unknown top-level metainfo
(creation date, url-list, encoding and extension keys) across tracker and
metadata rewrites; comment/created-by editing is exposed on paused torrents via
TUI and Android, and Android supports remove-with-data. Further Java 2.14.0
candidates are tracked in `docs/FEATURE-PARITY.md` §10 and `PARITY-014`.
Reseed `netid`/multi-source acceptance, Streaming admission counters, SAM 3.3
`LISTEN_PROTOCOL`, local HTTP Basic/Digest/SOCKS5 authentication and
server-tunnel filters were implemented in later static increments; see the
2026-10-26 continuation below and `docs/FEATURE-PARITY.md`. NetDb
admission/refresh, peer/tunnel inventory, layered torrent bandwidth and live
differential validation remain open. No compiler, CTest, sanitizer,
fuzzer, Android/Gradle/device, Java peer or workflow validation exists.

## Upstream openssl post-tip verification (2026-10-21)

`UPSTREAM-007` is verified/implemented by static analysis, pending CI
compilation and pending CI tests. Read-only remote inspection confirms
`9725b8b227293a796c069ac270fa6b5b47cf9a13` is still the `openssl` branch tip and
there is no later commit. The reviewed `de32c8c3..9725b8b2` six-commit
continuation remains the complete window. Fork-side integration gaps from
`9725b8b2` were closed: self-unannounce on stop/remove, a reserved local DHT
peer slot, removed-torrent suppression, upstream empty-bucket predicate
fallback, and test-visible proxy status constants for 400/431/500/502/504.
The bounded I2PTunnel HTTP parser now rejects obs-fold continuations and pins
mixed-case Proxy-Connection. `137dde2f` is recorded as having no applicable
hunk, including its false-positive RPM `0%{?rhel} <= 9` condition. No compiler,
CTest, sanitizer, fuzzer, live proxy/DHT/peer or workflow validation exists.

## SSU2/NTCP2 continuation (2026-10-21)

`NET-162`/`NET-163` are implemented by static analysis, pending CI compilation
and pending CI tests. SSU2 receive/ACK state is monotonic after late packet 0;
unauthenticated wrong-type packets cannot trigger handshake retransmission;
session removal is identity-checked; failed SessionCreated discards Noise
state; resend throttling is corrected; PeerTest msg 1 validates the authenticated
source address and endpoint; PeerTest/RelayIntro reject private/reserved targets;
PeerTest timestamps use the Java ±120 s window; RelayIntro HolePunches are
rate-limited; and late `Established` callbacks are posted rather than lost.
NTCP2 uses the Java 2.14.0 459..4048 msg3p2 bounds and applies banned
termination to the peer profile. NTCP2 options/padding and delayed-close fail
state remain tracked. No compiler, CTest, TSan/ASan, fuzzer, live peer or
workflow validation exists.

## Cryptography continuation (2026-10-21)

`NET-164`/`CRY-215..CRY-225` are implemented by static analysis, pending CI
compilation and pending CI tests. CSPRNG seeds and fail-closed peer ordering,
multi-buffer AEAD failure handling, ratchet/AES/NTCP2 zeroization, the full
0..65535 tag boundary with eviction and NEXT_KEY limits, automatic NSR/ACK
fallback on every `ClientDestination`, LS2 RSA-transient policy, Ed25519 point
validation, GOST RFC 7091 `e=1` normalization, SSU2 KEM/version fallback,
fail-closed `i2cp.leaseSetEncType`, and I2CP private-key length validation are
in the worktree. The NSR timer lifecycle test, the deliberately stricter empty-clove NS policy,
provider PQ transcripts and all dynamic evidence remain pending. No compiler,
CTest, sanitizer, fuzzer, Java peer, OpenSSL/LibreSSL provider or workflow run
exists; do not describe these paths as validated.

## netDb/LeaseSet continuation (2026-10-21)

`NET-165`/`DB-115..DB-123`/`LS-122..LS-125` are implemented by static analysis,
pending CI compilation and tests. Clove origin is preserved for direct-only
DLM/DSM policy; client DSRMs are bound to queried peers; lookup/flood throttles
are bounded; fresh zero-address RIs are storable but unselectable; RouterInfo
persistence and file replacement are atomic; reseed preserves self and is
fenced by Stop; encrypted LS2 rejects RSA blinded types; LS2 PopulateLeases is
a no-op; Meta expiry follows the latest entry; LS1 buffers are canonicalized.
Reply-key 0x12 remains intentionally fail-closed (no Java 2.14.0 sender/KDF).
No compiler, CTest, sanitizer, fuzzer, live floodfill/Java peer or workflow run
exists; do not describe these paths as validated.

## Tunnel-build/I2NP/Garlic continuation (2026-10-21)

`NET-166`/`TU-102..TU-106`/`I2NP-006..I2NP-010`/`GAR-001..GAR-004`/
`CONC-006`/`CONC-007` are implemented by static analysis, pending CI
compilation and tests. Duplicate peers, zero transit IDs, zero-hop/variance
publication, shared-RNG shuffling, OBEP LOCAL delivery, clove type whitelists,
gateway sizing/inner expiry, IV replay/reassembly caps, clove freshness,
fallible encryption and custom-selector/config ownership were corrected. Tunnel
keys, build records and hop Noise state remain core-only; no multiprocess
boundary was widened. No compiler, CTest, sanitizer, fuzzer, live tunnel/Java
peer or workflow run exists; do not describe these paths as validated.

## SAM/I2CP/Streaming/Datagram continuation (2026-10-21)

`NET-167`/`SAM-117..SAM-121`/`I2CP-109..I2CP-111`/`STR-108..STR-112`/
`DG-108..DG-110` are implemented by static analysis, pending CI compilation and
tests. Per-port accept teardown, subsession validation, SESSION STATUS errors,
HELLO tokenisation, balanced shutdown, blinded HostReply store-key checks,
single terminal I2CP status, staged CreateLeaseSet2 keys, bounded saved packets,
locked stream lookup, ping/pong ports, SYN validation, terminated-send guards,
Datagram3 authentication and identity refresh were corrected. I2CP key/owner
publication under `i2cp.singlethread=false` remains a TSan residual. No
compiler, CTest, sanitizer, fuzzer, Java peer or client run exists; do not
describe these paths as validated.

## User-services continuation (2026-10-21)

`PARITY-015`/`HTTP-101`/`SOCKS-101`/`RS-102..RS-106`/`AB-101..AB-105` are
implemented by static analysis, pending CI compilation/tests. HTTP/SOCKS use
case-insensitive I2P classification and refuse loopback/private clearnet
targets; SOCKS accepts IP literals and enforces port/private rules; address
book adds `.i2p.alt`, `www.` fallback, bounded subscriptions and tombstone
enforcement; reseed verifies TLS chain/hostname and bounds SU3/ZIP/entry sizes
and freshness. HTTP/SOCKS authentication, full response-header limits,
server-tunnel TLS config, changed-section reload, per-tunnel inventory/start-
stop and Android replace UI remain open. No browser/web console was introduced.
No compiler, CTest, sanitizer, fuzzer, Java peer, live proxy/reseed or device
run exists; do not describe these paths as validated.

## Multiprocess trust-boundary continuation (2026-10-21)

The supervisor/storage/logging continuation is implemented by static analysis,
pending CI compilation and tests. The Linux supervisor now uses
`ApplyLinuxSupervisorSandbox` (no-new-privs and capability/bounding-set drop)
rather than installing inherited Landlock/seccomp/network-namespace domains;
each exec'ed worker applies its own role profile so storage and network
children retain their delegated capabilities. Log-worker replacement uses
bounded exponential backoff/cap/stable reset, and the logger queue is bounded
with a dropped-record counter.

The OpenBSD on-demand torrent-storage broker is disabled because its worker
creation required `exec` after the broker sandbox. The bounded worker pool
uses validated roots as inherited fd4 and typed, descriptor-free IPC.
Router storage treats worker-level rejection separately from transport failure.
Worker channels must be descriptor 3, so they cannot alias inherited root
descriptor 4. Prepared regressions cover supervisor bootstrap delegation, queue
saturation and transient storage failure.

Do not claim global privilege separation. The core still owns transport
sockets, most netDb/profile/address-book/destination-key persistence and
long-term keys. Network and crypto workers remain policy-builder-only; no
single supervisor owns all workers. No compiler, CTest, sanitizer, fuzzer,
OpenBSD/Linux/Windows runtime, Android device, package, live-peer or workflow
run exists.

## IPC protocol consolidation (2026-10-21)

`PRIVSEP-002/013/015` are implemented by static analysis, pending CI
compilation and pending CI tests. Protocol v2 (minimum v1) adds typed `Error`
replies and a shared endpoint operation allowlist; path fields use fallible
bounded encoders. Log configuration is acknowledged by a bounded Ping/Pong
handshake. Storage request IDs are strictly increasing and storage operation
failures return typed errors without poisoning the channel. The OpenBSD broker
reports capacity/path/replaced-root rejection without killing live workers and
adopted channels are revalidated. Empty seqpacket records are not EOF;
`imsgbuf_read` buffered frames are drained; Windows oversized records terminate
the pipe and `AcceptBound` binds PID/session.

Residual: no automatic storage-client reconnect/generation fencing, explicit
transaction cancellation IDs, complete Channel error taxonomy, Windows daemon
wiring or dynamic validation. Do not claim the IPC consolidation validated.
No compiler, CTest, sanitizer, fuzzer, OpenBSD/Linux/Windows runtime, device or
workflow run exists.

## OpenBSD supervisor/storage continuation (2026-10-21)

`OPENBSD-SBX-6/7` are implemented by static analysis, pending OpenBSD CI
compilation and tests. The storage broker no longer performs `openat()` after
pledge and needs no `rpath`; it passes the immutable root at fd4 and the worker
walks/validates the relative delegated path before applying pledge/unveil.
Forwarded workers are disowned so broker exit cannot kill in-flight fsyncs;
detached children are reaped and launches use a replenished one-minute window.
A broker timeout is not treated as a dead broker.

Storage policy now requires a non-empty absolute unveil root and drops unused
`fattr`/`flock`. `ImsgChannel::AdoptValidated` validates socket type, CLOEXEC
and `getpeereid` before enabling fdpass, preserves caller descriptor ownership
on compose failure and poisons on send timeout. Network policy has explicit
`socketHandoff`/`routeInfo`/optional DNS flags and `ValidatePreopenedSocket`,
but no transport backend is claimed. Networking/crypto separation, core
`inet` removal and router storage under the broker remain pending. No OpenBSD
runtime, compiler, CTest, sanitizer, fuzzer or workflow run exists.

## Linux multiprocess hardening continuation (2026-10-21)

`PRIVSEP-016` is implemented by static analysis, pending CI compilation/tests;
`PRIVSEP-017` remains pending. Linux adopted channels check AF_UNIX/seqpacket,
reject listeners and enable SO_PASSCRED; empty records require credentials and
are flood-bounded. Worker exec sets `PR_SET_NO_NEW_PRIVS`. Seccomp denies
process-memory, pidfd, handle, userfaultfd, bpf and perf syscalls in addition to
ptrace/io_uring/socket. The close() fallback uses RLIMIT_NOFILE, and supervisor/
log worker close inherited socket stdio. Storage roots carry dev/inode identity; both clients keep O_RDONLY
directory descriptors because the worker fsyncs parents. Linux rejects the
OpenBSD-only inherited-root roles.

Residual: deferred pidfd reaping, total stop budget, cgroup v2/kill,
kill/tgkill self-filtering, descriptor classification and actual network
worker separation. Kernel floors/fallbacks are documented in
`docs/security/process-capabilities.md`. No Linux runtime, compiler, CTest,
sanitizer, fuzzer or workflow evidence exists; do not describe it as validated.

## Windows multiprocess hardening continuation (2026-10-21)

`WIN-003` is implemented by static analysis, pending Windows CI compilation and
tests; `WIN-004/005` remain open. Message-mode Named Pipes remain the Windows
transport; ncalrpc/MIDL is not migrated. Overlapped I/O is cancelled and
drained before release, timeouts/malformed frames close the channel, rejected
peers re-arm the listener, ConnectBound authenticates server PID/session, and
per-spawn pipe names use BCryptGenRandom. Restricted tokens delete all parent
privileges, add LUA_TOKEN for elevated parents, and Job Objects carry
exception/process/job memory and basic UI limits. ConfigureLogFd is rejected on
the descriptor-less Windows transport.

Residual: no Windows `--privsep-worker` entry/supervisor/daemon wiring, no
AppContainer/LPAC token construction, no per-role storage/network ACL or WFP
enforcement, and no Windows runtime/cross-user/AppContainer evidence. Do not
describe Windows separation as validated.

## Android multiprocess/SAF continuation (2026-10-21)

`AND-020/021` are implemented by static analysis, pending manual Android CI and
device tests; `AND-022` remains pending. JNI inbound strings are UTF-16-decoded
with NUL/surrogate rejection; start diagnostics are bounded. SAF tree selection
validates grants and releases replaced ones, export grants are persisted for the
duration of the write, close/release no longer retire the broker on timeout,
broker close is queued, cancellation is operation-scoped, created document names
are checked, and display-name `:`/`\` are accepted. Activity destruction still
does not stop transfers (`stopWithTask=false`, persisted `should_run`), and
`MY_PACKAGE_REPLACED` resumes only an already-requested router.

Do not claim Android UID/process separation: a second `android:process` shares
the UID, `isolatedProcess` cannot retain persisted SAF grants, and INTERNET is
per-UID. Router AIDL, session-scoped SAF authorization, moving document import/
creation into the broker, a minimal SAF seccomp library and device/CI evidence
remain pending. No Gradle/NDK/Lint/device run exists; do not describe it as
validated.

## Static compilation/linkage audit continuation (2026-10-22)

The audit starts from published `e669765d`; BUILD-018 and TEST-023 remain
Implemented / static, Pending CI compilation and Pending CI tests. Six
specialized reconnaissance areas and a second test review cover the recent
C++23/protocol/IPC/torrent/TUI/tools/Android/build seams. The detailed evidence
and configuration limits live in `docs/static-build-audit.md`.

Boost.JSON/URL require compiled targets and matching installed dependency
discovery; they are not supplied by public headers alone. Translation helpers
are canonical `i2p::i18n::tr`/`ntr` with global compatibility aliases. Keep the
Landlock stable UAPI layout/runtime rights and absent-header fail-closed path;
old build headers must not silently remove kernel-supported restrictions.
Windows header SDK/macros are shared target requirements; PE hardening flags
must not be replaced by ELF linker options. Pinned Material 1.14.0 supports
both text and resource-ID hint overloads; verify dependency source before
classifying an API call from memory.

These are static corrections only. No compiler, configurator, test, project
validator, workflow dispatch, commit or push occurred for this increment.
ANDROID-017 subsequently corrects native startup ownership by static analysis;
ANDROID-018 tracks partial-init cleanup. Neither this audit nor source/fixture
fixes establish runtime or global privilege separation.

## Independent development continuation (2026-10-22)

CONC-009 synchronizes individual `RouterProfile` state, returns canonical cache
instances and endpoint copies, serializes per-profile Save/Load and retains
dirty updates on write failure. Map eviction requires sole shared ownership;
callers must retain shared_ptr ownership while accessing a profile. Global
profile-root initialization and delete-versus-save coordination are addressed
by CONC-010 below; do not claim complete persistence isolation.

ANDROID-017 uses `DaemonLifecycle.h` as the sole native start-transition owner
under `NativeCallGuard`; the adapter must invoke `Daemon.start()` while the
owner has published Starting. The helper does not solve generic partial-init
cleanup (ANDROID-018). TOOL-012 keeps IPv4 legacy firewall fragments unchanged
and explicitly prefixes IPv6 with `ip6tables`; positive CLI fixtures are signed
at CI runtime by a non-installed helper, with no checked-in private keys.

All three slices are Implemented / static, Pending CI compilation and Pending
CI tests. Host lifecycle tests do not establish JNI/device behavior. No local
build, test, project validator, workflow dispatch, commit or push was performed.

## Profile storage and failed-init continuation (2026-10-22)

CONC-010 fixes the profile root for the process lifetime and serializes storage
IO/expiry cleanup. Save uses flushed same-directory atomic replacement; POSIX
rename followed by failed directory fsync is an ambiguous durability result and
retains dirty state. NetDb shutdown drains postponed updates after its producers
stop. Embedders must stop their producers and provide exclusive data-directory
ownership. Cross-process enforcement, crash-left staging cleanup, hostile
ancestor/reparse changes and arbitrary retained mutators remain open. Never use
arbitrary-PID liveness probes after OpenBSD drops `proc`, or widen pledge for
staging cleanup. Unknown staging files must not be deleted on an assumption
of exclusivity that the caller has not enforced.

ANDROID-018 adds a common `DaemonInitTransaction` for logging, crypto, router
storage and router context. Register phases before acquisition; unwind context
persistence before revoking storage authority, retain the failing writer on
isolation failure, and reset the stopped logger destination for retry. This
only releases owned resources: durable identity/configuration and irreversible
pledge/unveil effects remain. Synthetic ledger tests do not execute production
rollback or establish cross-configuration retry safety.

Both slices are Implemented / static; Pending CI compilation; Pending CI tests.
No local build, test, project validator, workflow dispatch, commit or push ran.

## Receiver, queue and service-owner continuation (2026-10-22)

CONC-011 replaces Datagram port-only resets with identity-bearing registration
tokens. Keep tokens in their actual receiver owner and reset before releasing
raw callback targets. Registration requires a shared-owned DatagramDestination.
Reset outside receiver callbacks deactivates and drains after registry unlock;
reset from any receiver callback returns false without waiting to avoid
same-slot/cross-slot cycles. Such reset is not a destruction barrier. Preserve
historical port-specific wildcard fallback and release replaced callback
objects outside registry locks. Internal callers are migrated; no wire change.

CONC-012 coordinates tunnel/netDb admission with enqueue and shutdown close,
checks worker stop after waking, and drains stopped-generation messages after
join. NetDb clears both throttle maps under their mutex. Producers must be
quiesced across restart because posts have no generation token. CONC-010 expiry
now recognizes only canonical profile hashes at their exact shard and excludes
symlink leaves, staging, backups and unrelated files. Trusted hierarchy and
exclusive process ownership remain requirements.

ANDROID-019 uses owner-gated Executor views over one process FIFO. Submission
and retirement/barrier insertion share a short monitor. Accepted work drains
ahead of the old owner's mandatory stop, then new-owner work runs; old-owner
submissions reject and duplicate stale retirement cannot stop a newer owner.
Callbacks are epoch-fenced. Never run JNI/commands under the owner monitor,
shut down the process FIFO from a Service, or bypass NativeCallGuard.

TOOL-013 clears CDPATH during static-package root capture and makes SAM reply
mismatches exit nonzero. Manual packaging CI ShellChecks maintenance scripts
and uses a fake nc for error propagation; this does not establish live SAM
interoperability. All slices are Implemented / static; Pending CI compilation
and/or Pending CI tests. No local compiler, test, project validator, workflow
dispatch, commit or push ran.

## Static compile/link audit continuation (2026-10-25)

A read-only, multi-subsystem static audit followed the cancelled manual runs.
Uncommitted corrections close the `daemon/I2PControl.cpp` namespace brace and
`steady_timer::cancel()` errors, add direct `<cstdio>`/`Crypto.h`/OpenSSL
includes, replace `ip::port_type` (Boost 1.76+) with `unsigned short`, remove
dead `NetDb::ManageRequests` and client UDP cleanup declarations, and remove
the warnings from `HTTPProxy`, `RouterInfo`, `Reseed`, `LinuxSandbox` and the
torrent metainfo builder.

Build-graph corrections: a `CheckLanguage(RC)` probe (Windows platform modules
normally enable RC themselves) and the `version.h` include for the Windows
resource script, `CURSES_LIBRARY` (not the optional ncurses name)
for the wide-entry probe, `I2PD_HAVE_SSL_SET1_DNSNAME` and
`I2PD_HAVE_OPENSSL_MLKEM_H` probes with `Crypto.h` fallbacks,
`I2PD_INSTALL_CONFIG` for packagers that ship their own examples, and an APK
assertion for the relocated reseed certificates.

Torrent corrections: administrative start/stop/reannounce posts hold
`weak_from_this().lock()` instead of raw `this`, the no-destination shutdown
path stops owned storage workers, and `CreateTorrentFileContent` keeps
generated values in a `std::deque` so stored views cannot dangle. TUI startup
retries a UTF-8 `LC_CTYPE` and undefines every `KEY_Fn` macro it maps.

Reseed parity: `AppendReseedNetId` adds Proposal 147's `netid` parameter to
SU3/directory URLs, and server selection uses Java 2.14.0's two-server,
100-router-info acceptance threshold. `test-reseed-zip-bounds` covers URL
composition. Streaming admission uses fixed per-peer/total minute/hour/day
windows shared per `ClientDestination`; it keys on the ratchet static key
(Java uses the destination hash) and `limitAction` rejection bytes remain
open. `test-streaming-throttle` covers the counters. SAM 3.3
`LISTEN_PROTOCOL`/protocol-aware RAW dispatch (`test-sam-subsessions`) and
local HTTP Basic/SOCKS5 RFC 1929 authentication (`test-proxy-auth`) were
implemented statically in that increment; the later 2026-10-26 continuation
added opt-in RFC 7616 Digest, with live Java differential vectors still
pending.

Modernization continuation (static): `modern::ScopeExit` replaces the removed
`Defer`/`SaveStateHelper` helpers, `i2p::expected` provides
`value_or`/`and_then`, memory pools use typed deleters instead of
`std::function`/`std::bind`, and the I2NP clove allowlist is a `constexpr`
table. Wire/persisted formats, IPC/log tokens and security policy are
unchanged. `test-modern` covers the new vocabulary.

Memory/concurrency continuation (static): `Stream` holds a strong
`StreamingDestination` and `Stop()` runs on the owner io_context; the
default/per-port streaming destination registry is mutex-guarded; `SSUExt`
introducers are snapshotted under a mutex for SSU2 readers; `TorrentFile`
serializes handle/authority changes; SOCKS defers pipelined input behind the
RFC 1929 reply and both proxies bound their handshake; `ServiceAcceptor` caps
concurrent handlers; `I2PControlService::Stop()` detaches from its own io
thread; SAF `SafEnv` clears a failed local-frame exception.
SSU2 reassembly also charges a bounded out-of-sequence fragment/byte budget.
`tests/check-control-security.cmake` pins these contracts. These did not make
`TorrentsTunnel::InitTorrentFiles` service-thread-only at that point (later
split by the 2026-12-25 continuation) nor close the residual
SSU2/RouterInfo/ratchet/datagram races tracked by SEC-025.

Build-system modernization (static): `i2pd_apply_dialect()` owns the
capability/Asio/Windows compile contract; `libi2pd` publishes one merged
Windows import list; the daemon common source list is shared with `i2pd_jni`
and Android no longer builds the AF_UNIX TUI server; `CheckAtomic` reports
`I2PD_ATOMIC_LIBRARIES`; static builds reject sanitizer/JNI combinations;
Boost.Container is optional for static Boost.JSON; `i2pd_privsep` installs its
exported headers; `i2pdConfig.cmake` supports component-aware consumption;
torrent tests are conditional; `tests/Makefile` forwards to the root; presets
use schema 5. Android defaults to arm64-v8a with c++_shared and BOTH find-root
modes. Manual packaging now includes static-musl and container-image jobs.
None of these changes has build, package or device evidence.

OpenSSL 4/provider continuation (static): HKDF uses `EVP_KDF`/`OSSL_PARAM`
on probed providers and retains the legacy bridge for LibreSSL; CMake stamps
probe results by backend and runs one linked modern-API probe; both
`SSL_set1_dnsname` and `SSL_set1_host` are probed with a configure failure when
neither exists. SipHash pins a 16-byte MAC, ML-KEM probing encapsulates and
decapsulates, required provider algorithms (including Ed25519) fail daemon
startup, TLS contexts set an explicit 1.2 floor, and I2PControl verifies the
certificate/key pair. DSA/ECDSA DER encoding is sized by the encoder, RSA
rejects a modulus that does not fill the wire field, Ed25519 checks digest/BN
operations, ECIES/ElGamal propagate failure and cleanse secrets, reserved EC
LeaseSet2 types are never installed, and the preferred type follows the keys
actually created. `famtool` writes its private key atomically. None of this has
compile, backend, provider, device or live-peer evidence.

Still open at that time (the `InitTorrentFiles` split was implemented
statically by the 2026-12-25 continuation): `TorrentsTunnel::InitTorrentFiles`
mutates session objects from the disk worker, Android D8/R8 Java 25 dexing
evidence, and the PARITY-014 feature backlog. OpenBSD `WANTLIB`/libutil and the shared capability macro set
of `i2pd_privsep` are corrected statically. Status: Implemented / static; Pending
CI compilation; Pending CI tests. No compiler, test runner, project validator
or workflow was executed.

## Upstream openssl continuation (2026-10-25, static)

UPSTREAM-008 covers `9725b8b2..5bcf6101` (fifteen commits, seven files). Only
torrent code changed in a way that applies here: BEP 3 cancel that removes a
queued request and keeps the BEP 6 `m_IsFast` reject gate, `BlockReceived`
returning *applied* so duplicates cannot trigger re-hash/persistence/accounting,
`TorrentComplete()`, `eTorrentErrorFilesystem` with an atomic `Torrent::m_Error`
published from the disk worker, BEP 15 default datagram-tracker port applied at
the use site rather than in the stored URL, `SendBuffer` piece sending without
an intermediate vector, files closed on stop before the resume snapshot, and
rate resets. `b31431ba` and `5bcf6101` were already equivalent (the DSA path is
stricter here). GNU `Makefile.linux` and the removed Debian quilt patch stay
omitted, and no web console or legacy build file returns.

At that review `Signer::Sign` was still `void`; all-zero signature
publication on a provider without DSA remained a planned fallible-interface
change, not a fix. Superseded (source review 2026-12-24): `Signer::Sign`
now returns `bool`, `Signer::SignVerified` verifies before publishing, and
LocalLeaseSet2/
LocalEncryptedLeaseSet2 self-verify; `CRY-236` is Implemented / static.
Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, test runner, workflow dispatch, commit or push occurred for this
window.

## Feature-parity audit continuation (2026-10-25, static)

The operator blocklist (`libi2pd/Blocklist.*`) is parsed into an immutable
snapshot published before `NetDb::Start()` loads cached RouterInfos; readers
must never lock. Explicit `ADMIN BLOCKLIST-RELOAD` validates a complete
nonempty replacement and swaps the snapshot atomically, while preserving the
last snapshot on rejection and revoking reload at Stop. Hostnames are skipped,
IPv6 uses the Java `;` form, and country/GeoIP or automatic file watching do
not exist. Runtime router bans are memory-only (1024, cleared on restart). The
NetDb lookup budget is floodfill 14 / non-floodfill 3 per reply tunnel, and a
non-floodfill drops EXPL/ANY before charging it.

Automatic address-book merges must keep any destination that existed before the
merge; only an explicit operator add/replace may re-point a name. Subscription
sources are edited through the closed typed verbs and rewritten atomically; the
Android JNI admin allowlist stays closed.

Tracker announces separate local selection from swarm accounting: `left` and
`event=completed` are whole-torrent, local Seeding/promotion stay
selection-based, advertised intervals are floored at 15 minutes and failure
retries are capped at 30 minutes.

Deferred and tracked: server-tunnel `filterDefinition` plus the pre-accept
reject seam shared with Streaming `limitAction` (PARITY-017), HTTP Digest and
per-tunnel control (PARITY-019), netDb propagation parity (PARITY-020), Snark
session limits/uploader slots/durable magnets (SNARK-011), and Android bridges
for the new admin verbs (PARITY-018). Status: Implemented / static; Pending CI
compilation; Pending CI tests. No compiler, test runner, device, live peer,
workflow dispatch, commit or push occurred.

## NTCP2/SSU2 hardening continuation (2026-10-26, static)

Transport wire invariants are load-bearing: the NTCP2 SessionCreated padding
table follows spec/ntcp2-hybrid (v4 1168, v5 1648, 3296-byte buffer equality);
a data-phase AEAD failure must drain 18..1041 bytes with a 10 s deadline before
reason 4 and must never write earlier; clock skew terminates with reason 7 only
after SessionConfirmed; a foreign netID is banned/reason 17 and exposed through
`RouterInfo::HasForeignNetId()`. Do not reintroduce an immediate AEAD-failure
reply or widen the padding table.

SSU2 HolePunch/Introduced payloads are limited to DateTime, Address,
RelayResponse, Padding and Termination. PeerTest never publishes an address from
msg 5, msg 7 is corroborated against the Charlie learned in msg 4, msg 4→6
targets pass endpoint/reserved/blocklist checks, and inbound/PeerTest admission
is capped. `Established()` in `SessionConfirmedSent` requires an ACK covering
packet 0. Relay tags are non-zero, first-wins and expiring; `m_Address` is
mutex-guarded for cross-thread readers; fragment reassembly charges the fixed
slab with a 128 KiB per-message budget, 64 fragments per message and 32
incomplete messages per session; published/effective IPv6 MTU is capped at
1488.

Open and tracked: NTCP2 admission/options/establisher-thread socket ownership
and the undeadlined length read (NET-172); SSU2 socket sharing, memory-pool
lifetime after deferred teardown (SEC-025), proximity checks and cleanup
granularity. Status: Implemented / static; Pending CI compilation; Pending CI
tests. No compiler, test runner, sanitizer, Java peer, workflow dispatch,
commit or push occurred.

## Cryptography modernization continuation (2026-10-26, static)

Ratchet splits are selected by the first inbound tag, not by the last New
Session Reply sent; tag exhaustion opens a new session instead of destroying
the readable one; NSR payloads allow only DateTime/Garlic/Options/Padding; the
inbound tag window is capped at 320. Do not restore the overwrite/Remove
behaviour.

X25519 key generation must fail closed: zero private or public material may
never be persisted, published or pooled, and `X25519Keys` stays non-copyable
with public-key derivation. Ed25519 secret scalars/nonces use
`BN_clear_free`, the hand-rolled verifier rejects `S >= L`, and off-curve
points fail closed. The b33 two-byte signature-type flag is rejected like Java;
RSA RouterInfo identities are rejected on the netDb path;
`i2cp.leaseSetEncType` is strict and unknown LS2 key sections stay inert.

ML-KEM availability requires a real round trip on every backend; hybrid Noise
initialisers are fallible. An SSU2 Retry authenticated only by the public intro
key may not change version unless the signed RouterInfo advertises that exact
maximum, and NTCP2 never randomly downgrades a PQ peer.

Open and tracked: type-5/7 NSR vectors (CRY-206..214), capacity-wide secret
cleansing (CRY-237), adaptive ratchet/ElGamal ordering and the 200 ms multi-NS
gate (CRY-238), variable-time provider-free Ed25519 signing, and
LibreSSL/restricted-provider lanes. (Superseded source review 2026-12-24:
fallible `Signer::Sign` and LS2 self-verification are implemented
statically, closing CRY-236.) Status: Implemented / static; Pending CI
compilation; Pending CI tests. No compiler, test runner, sanitizer, provider
matrix, Java peer, workflow dispatch, commit or push occurred.

## netDb and LeaseSet continuation (2026-10-26, static)

Garlic origin is two-dimensional: `fromClove` alone is not enough. A clove of a
directly received garlic may carry a DatabaseLookup and keeps a DatabaseStore
reply token; a clove of a tunnel-delivered garlic must be dropped for lookups
and stored without token/ack/relay for stores. Preserve the `fromTunnel`
marker; never relabel tunnel garlic as direct.

Transport RouterInfo request-flood forwarding requires floodfill mode and the
per-key FloodThrottler. netDb keeps a bounded inbound queue and a deterministic
new-RouterInfo cap that never drops updates and bypasses during reseed; Java's
probabilistic pdrop/go-away remain open.

RouterInfo persistence uses `fs::AtomicWrite` and binds the file stem to the
parsed identity hash; staging and mismatched files are removed. Replacement
installs the validated candidate instead of mutating the stored object.
Selection filters and store validation must use the non-creating profile
lookup and never perform disk I/O under netDb locks.

A MetaLeaseSet is accepted only with zero revocations and header `expires`
equal to the latest entry (Java re-serialises and verifies that canonical
form). An encrypted LeaseSet reply replaces the client cache only when its
signed outer published time is strictly newer. Reply-key 0x12 remains
fail-closed: Java has no sender/KDF and answers cleartext; do not invent a KDF
or a cleartext fallback.

Open and tracked: exploratory garlic forwarding, encrypted RI/EXPL replies,
probabilistic store admission/go-away, per-use stale-RI expiry, throttle
eviction, `m_AcceptUpdates` ordering, asynchronous reseed, local RI address
COW (SEC-025) and netDb pool lifetime. (Corrected 2026-12-24: client
MetaLeaseSet resolution I2P-016 is not a Java 2.14.1 gap and is Dropped;
Java client send paths reject MetaLeaseSet with
STATUS_SEND_FAILURE_META_LEASESET and do not follow Meta entries, while
native I2CP reports the MetaLeaseSet status. Reverse blind-data cache
remains `PROP-2005`.) Status:
Implemented / static; Pending CI compilation; Pending CI tests. No compiler,
test runner, sanitizer, Java peer, live floodfill, workflow dispatch, commit
or push occurred.

## Tunnel, I2NP and garlic continuity (2026-10-26, static)

`PlanTunnelBuildRecords()` is the only authority that maps a configured hop
count onto the 4/8-entry short-build record table. A path it rejects must fail
with `eTunnelStateBuildFailed` before a record byte is written; never index
`recordIndicies[]` or `m_Records` by a hop number that was not planned.
`ClampTunnelLength()` owns the configured/variance bounds (inbound reserves the
phony record) and must run in the constructor, in `Reconfigure()` and in
selection. `CreateBuildRequestRecord()`/`EncryptECIES()` return `bool` and zero
the whole record on any provider, agreement or AEAD failure; a partially
written record must never reach the next hop.

A transit build request is replay-filtered by its derived reply key in a
bounded 8-minute decaying table; the key is a secret and is never logged.
Relayed requests use ~25 s and replies ~60 s (Java `BuildHandler`), and build
payload sizes are exact (no trailing bytes). A failed `CreateI2NPMessage()`
must abort the relay/reply.

Fresh peer selection, explicit peers and tunnel reuse share
`IsRouterUsableForTunnel()`; a failed or test-struck path is never reused. The
custom tunnel selector must stay a `TunnelPeerSelectorHandle` (weak owner
pinned for the whole call) — never a raw selector pointer. The three
one-hop/paired builders must pass the peer's real `CompatibleTransports` mask,
not a boolean.

Pool builds count in-flight requests, apply the 3→2→1 failure ladder with a
10–240 s delay and reset on success. Tunnel tests persist across management
ticks with a 7.5–15 s per-path deadline, fail only on the third consecutive
strike, keep their strike counter separate from the state machine, skip a test
when the inbound tunnel carried traffic within 40 s and never publish a
`TestFailed` tunnel in a LeaseSet.

`HandleI2NPMessage()` applies the Java 90 s past / 240 s future expiration
window before the type switch (`TunnelData` is exempt: the endpoint has its own
IV filter) and then a bounded two-generation duplicate filter keyed by message
ID, expiration second and a router salt. Cloves use their own
destination-salted filter and must not be recorded by the router-wide one.
`DeliveryStatus` is exactly 12 payload bytes and a `DataMessage` must declare
its whole payload.

Garlic sessions serialize their state with `m_StateMutex` and the provider
`HKDFContext` is per-thread. A destination must snapshot `m_Sessions` /
`m_ECIESx25519Sessions` and call session methods outside `m_SessionsMutex`: a
self-registering session takes the state lock first, so iterating the map while
holding it and calling into a session is an ABBA deadlock. The destination
garlic queue is bounded (256). A clove payload announces 1..32 cloves; a stale
or foreign clove is skipped while the walk continues; the tunnel-only allowlist
applies only to `fromTunnel` garlic; a full ElGamal tag budget must not discard
the payload; ROUTER-mode ratchet cloves are rejected rather than forwarded in
cleartext.

Garlic processing and live tag state remain core-only. The delegated
storage role may persist opaque private tag files, as it does key files.
Never add encryption, decryption or tag lookup operations to IPC.
Open and tracked (historical snapshot; later memory-pool lifetime, SSU2
endpoint snapshots, RouterInfo address-slot COW and NTCP2 partial-length/
handshake barriers were closed statically by AUDIT-DEC24-03/04): NTCP2
established-session cap, 12-byte options and full establisher-thread socket
ownership (NET-172), SSU2 socket sharing (SEC-025),
`TorrentsTunnel::InitTorrentFiles` disk-domain mutation, Java B1/B2/B3
payload-size normalisation and the netDb items above. Status: Implemented /
static; Pending CI compilation; Pending CI tests. No compiler, test runner,
sanitizer, Java peer, live tunnel, workflow dispatch, commit or push occurred.

## SAM, I2CP, streaming and datagram continuity (2026-10-26, static)

In a SAM `SESSION CREATE`, `PORT` is the local UDP forward endpoint and
`LISTEN_PORT` is the I2CP receive port (default 0/PORT_ANY). Never register a
`DatagramDestination` receiver on the forward port; use
`ResolveSAMSessionListenPort()`/`SAMStyleListenProtocol()` so a subsession is
keyed by `(STYLE, 17/19/20/LISTEN_PROTOCOL, LISTEN_PORT)` and receives only its
own datagram style. An established SAM control connection is never closed for
idleness: Java calls `setSoTimeout(0)` after HELLO, so only HELLO and a
partially received command line have deadlines. `SESSION CREATE`
(`DESTINATION=<private keys>`), `HELLO` (`USER`/`PASSWORD`) and datagram
payloads are secrets and must never be logged; add only non-secret outcomes.

`STREAM ACCEPT` and `STREAM FORWARD` are mutually exclusive per listen port and
answer `RESULT=ALREADY_ACCEPTING`; FORWARD is port-scoped. A missing ID is
`I2P_ERROR "ID not specified"`, a connect timeout is `RESULT=TIMEOUT`, duplicate
parameters close the connection, bare `SILENT`/`HEADER`/`KEY` mean true, and an
unparsable MIN/MAX HELLO bound is `NOVERSION` (I2P_ERROR is only for a line that
is not `HELLO VERSION`). When an armed acceptor is torn down, re-arm the oldest
queued ACCEPT for the same port; never arm one port's ACCEPT on another
destination.

`.b33.i2p` and implicit long-label names are blinded destinations, not address
book keys: validate the label (canonical base32, blindable type, bounded
length) and fail closed rather than falling through to base32/base64. A type-42
BlindingInfo is keyed by the unblinded signing key; its 32-byte DH private key
or PSK must be passed to `RequestDestinationWithEncryptedLeaseSet` (preferred
over `i2cp.leaseSetPrivKey`) and never truncated or logged. HostReply uses
Java's result codes 1/2/3/4/5/6, not a bare failure.

The I2CP listener is bounded (`i2cp.maxconnections`/`i2cp.maxsessions`, exactly
one release per admission) and every handshake/header/body read is asynchronous
with a cancellable deadline; never block the service thread with
`available()`/`read()`. CreateLeaseSet (CLS1) is accepted only for a matching
destination with a valid signature and matching ElGamal key, and remains
DSA-only: do not guess per-type private-key offsets.

`StreamingDestination::AcceptStream(timeout)` must use heap sync state and
unregister on timeout (a lambda in `m_Acceptor` must never capture caller stack
references). Acceptors are explicit registrations with tokens;
`RemoveAcceptor(token)` removes one and `ResetAcceptor()` completes every waiter
with `nullptr`. A retransmitted SYN for a closed stream is dropped by the
bounded recently-closed set and answered with one signed RESET; over-limit,
throttled and backlog-full SYNs are RESET, not silently dropped. No data packet
after CLOSE/RESET; duplicate SYNs do not reset the routing path.

Datagram framing is chosen per send (`eDatagramDefault` keeps the session
default); never rely on the destination-wide version for a SAM subsession.
Identity/hash receivers are keyed by `(protocol, port)` with 0 as the explicit
catch-all and are never promoted from a port to the destination wildcard. Raw
receivers refuse 6/17/19/20, a 0xff protocol byte means 0, options are per call
and the (in)deflater plus the datagram session state are guarded.

Open and tracked: streaming TIME-WAIT/FIN retention and SYNACK-before-LeaseSet
ordering, `limitAction` responses, CLS1 non-DSA keys, day-scoped BlindingInfo
matching, 33–61 KiB Java datagrams versus the local 32 KiB bound,
`TorrentsTunnel`'s shared session-version mutation, and all dynamic evidence.
Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, test runner, sanitizer, fuzzer, SAM client, Java peer, workflow
dispatch, commit or push occurred.

## Application-services continuation (2026-10-26, static)

Proxy pages and logs are trust boundaries: never interpolate a client-supplied
`Host`/path or a configured outproxy URL (which may carry `user:pass@`) into
HTML, JSON, an error page or a log. Only `http` and CONNECT-`https` are proxied;
a plain request for another scheme is a 403 before any destination resolution.
Proxied responses use the client-response mode to strip hop-by-hop and
proxy-only headers; a proxied request must never forward credentials,
`X-Forwarded-For`-style identity headers or a full URI in a log. Digest auth is
opt-in (MD5/SHA-256, bounded nonce cache, `nc` replay, stale) and Basic stays
the default; never add `auth-int`/`-sess`/SHA-512-256/userhash half-way.

Server tunnels: `I2PServiceHandler::Terminate()` is virtual and teardown
snapshots handlers under the mutex before terminating outside it; a stopped
tunnel must close its live streams/sockets and be restartable. `filterDefinition`
is parsed into an immutable definition and evaluated by the streaming admission
predicate **before** a stream exists or a SYNACK is sent; filter denials are a
silent drop by default and `limitAction=reset` opts into one signed RESET.
`targetForPort.<port>` selects the upstream by accepted local port (443/22
without a mapping is reset), and only port 0 (or `defaultacceptor=true`) may own
the destination-wide acceptor.

A reseed job is cancellable (`stop_token`) with per-phase and per-host
deadlines; administrative reseed calls `RequestReseed()` and never blocks the
admin thread. Never delete cached RouterInfos because a downloaded bundle is
stale: skip and count stale entries. Never log `reseed.proxy` credentials or
put a URL in `ReseedState.lastError`. The blocking bootstrap reseed is the only
remaining synchronous path.

Address-book artifacts are written only through `fs::AtomicWrite`/
`AtomicWritePrivate` (no `ofstream`, no data taken through a symlink), and
`ADDRESS-ADD` never re-points an existing name: `ADDRESS-REPLACE` is a separate
typed verb. Subscription `#!action=delete` retracts only names recorded as
coming from that source; the `entry-sources.txt` sidecar is bounded and safe to
delete (it only disables retraction). Destination lengths (516–616) and host
label rules follow Java; a miss may be negatively cached for a short, bounded
time but a b33 name never is.

Auxiliary services: BOB is loopback-only legacy, caps sessions/lines, never
logs operands and requires `bob.allowgetkeys` for the private-key reply. The
I2PControl AF_UNIX path is validated by type/owner, `0600`, removed only while
it is still this process's socket, and requires a same-UID peer where the
platform exposes peer credentials; JSON ids and string values are escaped and
Java's error objects are returned. NTP replies are validated field by field
and a large offset needs three agreeing servers. UPnP mappings use a bounded
renewable lease and refuse a same-host IGD.

Administration stays a closed typed set (`ADMIN TUNNEL-START/TUNNEL-STOP`,
`ADMIN ADDRESS-REPLACE`, non-blocking `ADMIN RESEED`, existing subscription and
ban verbs) on the daemon-owned queue, surfaced by the native TUI and Android.
There is no generic config writer, no arbitrary path/URL argument and no web
console. New TUI strings should be added to all four catalogs; English fallback
is a temporary state tracked as `I18N-004`.

Open and tracked: HTTP keep-alive/pipelining, IRC `ircclient`/DCC, UDP/torrent
tunnels in the start/stop registry, synchronous bootstrap reseed, UPnP status
in the UIs, Windows local-socket peer credentials, feed retraction depending
on the sidecar, and all dynamic evidence. (Later continuations implemented
Streaming `limitAction` `http`/custom and `http503` under `PROP-2043`, and
address-book HTTPS fail-closed plus comment parsing under `PROP-2051`; TLS
fetching/redirects remained open here and were implemented statically by the
2026-12-25 continuation.) Status: Implemented / static; Pending CI
compilation; Pending CI tests. No compiler, test runner, sanitizer, fuzzer,
Gradle/device, live proxy/tunnel/reseed/IGD/NTP/BOB/Java peer, workflow
dispatch, commit or push occurred.

## Privilege-separation continuation (2026-10-26, static)

`privsep/Capabilities.h` is the single role×capability authority and encodes the
project invariant: no process role may set both `ExternalNetwork` and
`PersistentWrite`. The target core row has no write capability; the legacy core
row is recorded with it so the remaining gap is explicit, not assumed. Every OS
backend policy must be reviewable against exactly one row; do not add a role or
a capability outside that header, and do not mark a role "separated" because a
policy builder exists.

A worker role is bound to its spawner: `SpawnWorker*` writes
`[role-id u8 | 16-byte CSPRNG nonce]` into an anonymous pipe before `fork()`.
The child reads fd 5, closes it, and dispatches on the validated role before
touching the channel or applying its policy. Never put the role record on
`argv`, `environ`, a log line, the protocol channel or a file. Descriptors are
3 = channel, 4 = inherited storage root (OpenBSD), 5 = one-shot identity, ≥6
closed. Never reuse one of these numbers for a new purpose.

When `privsep.artifacts` is enabled, the data-storage worker exclusively
writes fixed address-book artifacts, subscriptions and tag files. Accept
only the closed inventory in `docs/security/ipc-protocol.md`. A configured
tunnel key path requires preprovisioning. Do not send arbitrary paths to
the worker. It also owns cache, profile and destination key artifacts
(`netDb/r*/routerInfo-<b64>.dat`, `peerProfiles/p*/profile-<b64>.txt`,
`destinations/<b32>.<type>.dat`). Names are canonical (44-char base64 identity
or `<52-char b32>.<keyType>`) and re-encoded before use; reject separators,
NUL, `..`, drive colons, symlinked/hardlinked/foreign targets. Writes use fixed
staging slots and an atomic no-follow replace (0600 for keys). The installed
writer is the only write path: a writer failure must never fall back to a
local filesystem write, and an enabled-but-unavailable worker must fail closed.
For registered private inputs, operations 35 and 36 (`ReadPrivateInput`
and `PrivateInputReply`, v6 floor) are delegated reads; current protocol
version 8 raised the selector ceiling to 96 bytes (request ceiling 109,
reply ceiling 8305) while v6/v7 frames retain the original 62/8258-byte
ceilings. Check `ClassifyPrivateInput` against every `ReadPrivateLeaf`
consumer, including nested TLS and Sybil paths, and validate intermediate
directories as real no-follow owner/mode-safe directories. An installed
writer without a reader cannot authorize direct reads. Distinguish these
operations from the network plan read before worker startup and from the
legacy cache and profile readers.

Storage channels are generation-fenced. A client restart bumps the generation;
replies from an older generation are dropped, a request-id collision or
exhaustion returns `Busy`, and an ambiguous write is never replayed. Restart
uses 250 ms→30 s backoff with 8 attempts in 60 s and a 60 s stable reset where
an exec'ed worker can be respawned (Linux); OpenBSD has no post-pledge respawn
in the core. A failed `router.info`/fixed-file save retains the last buffer and
retries on the next tick rather than silently dropping the update.

The log worker sanitises UTF-8 (invalid/truncated sequences and C0/DEL/C1
including U+009B), redacts the values of `password`, `privatekey`,
`private key`, `passphrase`, `secret` and `token`, stops appending at 64 MiB
with one non-secret notice (no rotation) and sends from a channel snapshot
outside the logging mutex. Never log credential, key or secret operands on any
path, including failure diagnostics.

Open and tracked (`PRIVSEP-022`): the network worker (listener/connect
handoff first), the crypto signing worker (fallible `Signer::Sign` first),
direct startup/read paths, torrent state/bootstrap
keys, a core write-denying Landlock profile, OpenBSD `sendfd`/post-pledge
respawn, Windows `--privsep-worker`/`WSADuplicateSocketW`, and broker subtree
registration. Do not claim global privilege separation: the core still owns
transport sockets and bootstrap keys. Status: Implemented / static; Pending CI
compilation; Pending CI tests. No compiler, test runner, sanitizer, fuzzer,
OpenBSD/Windows runtime, live peer, workflow dispatch, commit or push occurred.

## IPC consolidation continuation (2026-10-26, static)

`privsep/Protocol.h` owns the single `MessageSpec` registry: per type it
declares the minimum protocol version, direction, receiving roles, payload
ceiling and descriptor policy, and `Encode`/`Decode`/`AllowsOperation`/
`DescriptorPolicyFor` derive from it. Never reintroduce a hand-written role
switch in a worker, backend or test; add or change a row instead. A worker role
may receive request-direction types only and the requesting side reply types
only (`EndpointRole::Core`). `Pong` is the worker-to-core reply; a non-core
endpoint may receive `Error` and `TorrentStorageSupervisorReply`, because the
supervisor and broker issue their own requests. `ValidateMessageRegistry()`
must stay a compile-time assertion over a contiguous table.

Versioning is per type. `PROTOCOL_VERSION = 8`. `DataStorage*` requires 3,
advisory `Cancel` requires 4, Windows `WorkerHello` requires 5, direct UDP
worker operations require 6, the fixed-router-file read family (46/47)
requires 7 and the data-storage report list family (48/49) requires 8.
A type carried in an older header is `UnsupportedVersion`. Never
reinterpret it. Per-type payload ceilings are normative: an empty `Ping`
and a bounded storage frame are not interchangeable with the 64 KiB frame
maximum. Version 8 adds `DataStorageListRequest` (48, 5 bytes) and
`DataStorageListReply` (49, 10 + 8×1024 bytes, newest-first strictly
descending epoch list) for the Sybil report directory; the worker scans
at most 4096 entries and returns at most 1024. Listing is read-only;
writes/removes still use the artifact operations and never fall back
when the installed lister/reader/writer is missing.

Version 7 adds the Unix fixed-router-file read family on the router-storage
worker: `RouterStorageReadRequest` (46, received only by `RouterStorage`,
9-byte ceiling) and `RouterStorageReadReply` (47, received only by `Core`,
14 + 32768-byte ceiling), both descriptor-free. The request is `u32
generation | u8 file id (1..4) | u32 limit`; zero queries the complete length
and nonzero requests 1..32768 bytes. The reply echoes status
(`Ok`/`Missing`/`Rejected`), file id, generation, complete length and data
length; non-OK replies carry no length or data. The Unix worker accepts only
the four fixed leaves, validates a regular, single-link, worker-owned file
within 32768 bytes without following links, and scrubs its buffer on every
failure. The client scrubs output on every failure or absence, retires an
unrelated, malformed or refused channel and never replays a read. The daemon
installs the router persistence reader before initialization and revokes it
before stopping the worker; configured delegated storage or signer use
without a reader fails closed. On Linux the router signer additionally
requires delegated router storage in foreground, no-family, default-network
runs; failed or stopped worker retirement closes the channel, stops under a
bounded budget, falls back to `Disown()` on error and leaves no owned pid.
`RouterSignerWorkerPid`/`WorkerPid` are diagnostic observations, never proof
of readiness. Windows continues to use its supervisor fixed-file read path.

Serving endpoints run `Channel::EnforcementPolicy::Endpoint`: they enforce the
registry's descriptor presence and kind, close a rejected descriptor, answer an
*attributable* frame fault with a typed `Error` correlated by request id, and
tolerate at most `MAX_PROTOCOL_VIOLATIONS` (8) such faults before exit. A frame
is attributable only when magic, version and declared length agree; a corrupt
header must never be able to choose a request id. Credential and ancillary-data
failures stay fatal. A wrong-role or malformed frame is a bounded typed refusal,
never a reason to kill a worker; a duplicate `ConfigureLog` is a refusal too.

`Cancel` is advisory because the storage workers are single-flight and
synchronous. Never treat it as a rollback, never replay a request whose outcome
is unknown, and keep draining the outstanding reply so the channel stays in
sync. `Busy` covers request-id exhaustion and a busy slot without poisoning the
channel. A receiving endpoint must not be killed by an idle timeout: the
Windows message-mode pipe returns empty and keeps the handle.

A pre-opened log descriptor is a capability. Bind it to the configured path by
dev/inode identity, owner and `st_nlink == 1` before `fchmod` or sandboxing;
never accept an arbitrary same-UID writable regular file as the log sink. The
OpenBSD `imsg` adapter cannot carry a frame above `MAX_IMSGSIZE` (16 KiB), so a
larger per-type ceiling is POSIX/Windows-only until chunking exists. No explicit
version-negotiation handshake exists yet; compatibility is per frame. Status:
Implemented / static; Pending CI compilation; Pending CI tests.

## OpenBSD supervised-start continuation (2026-10-26, static)

No OpenBSD policy may contain the pledge(2) promises `exec` or `error`.
`exec` would let a restricted process start a new image; every worker is
created before its first pledge. `error` would turn a policy violation into a
recoverable errno and hide an operation the sandbox must refuse. Both names are
absent from the promise table and rejected by the builder, pledge-file parser
and applier, including `openbsd.pledge_file` selections.

Review spawn reachability as well as promise text: the shared worker launcher
must remain unreachable after the one-way process-creation barrier. An
external ports patch must include `Index:` headers and `diff -u -p` context;
record its base revision and preserve earlier local changes in the patch.

The log supervisor is a `stdio proc` process. It owns one active and one
reserve log worker that are created and configured before the supervisor
pledges; on failure it promotes the already-configured reserve and never
spawns or executes. The on-demand torrent-storage broker remains disabled.
Preconfigure detached workers for the explicit `privsep.torrentroots` list
before the one-way creation barrier. After pledge, claim each channel at
most once by canonical root and device/inode. A failed claim never spawns
a replacement. See `docs/torrent/storage-worker.md` for reservation scope.

The core's first and runtime promise sets come from one table. The first set
adds `unveil` and is installed after every worker exists; it includes `recvfd`
and `proc` only where required. No phase contains `exec`, `error`, `id`,
`chown`, `dpath`, `prot_exec` or `sendfd`. The runtime set must be a strict
subset and drops `unveil`.
`openbsd.pledge_file` is a true runtime subset selector, not an additive
list: an empty selection, comments, blank lines, unknown tokens, tokens outside
the runtime base and dangerous runtime tokens are refused, and the selected set
must retain every promise required by the configured window (stdio/rpath/wpath/
cpath/fattr, configured `recvfd`/`proc`/`mcast`). `proc` is selectable only
when the runtime base already includes it for `privsep.log` or
`privsep.reseedverifier`. Isolated logging requires `log = file` or
`log = syslog`; foreground/stdout is rejected because worker stdio is pinned
to `/dev/null`, and empty-path log configuration/policy is refused. Reserve
log-worker promotion honors the computed backoff and calls `NoteReady` before
stability accounting. `ForbidProcessCreation()` is installed only when the
runtime OpenBSD sandbox is active, and the supervisor restart monitor treats a
set barrier as terminal. `openbsd.unveil_file` entries must be absolute,
NUL-free and neither textually nor resolved `/`.

`privsep.user`/`privsep.group` are the worker identity. Resolve them with the
bounded resolver before the first pledge, reject uid 0, and publish the pair.
The forked child clears supplementary groups, sets gid then uid, and verifies
real/effective ids and an empty supplementary set before `execve`. A root core
with any isolation feature and no configured identity must fail startup with
the explicit identity diagnostic; do not silently skip a worker or broker. The
core itself is not chrooted or dropped by this mechanism. A delegated storage
root must be owned by the worker uid, not by the root core.

A worker is bound to its spawner by the 25-byte hello
`[role u8 | nonce 16 | uid u32 | gid u32]` written by the child after its drop
and read from fd 5. Require role/uid/gid agreement, a non-zero uid, exactly one
record, and close fd 5 before reading a frame. Descriptor contract: 3 channel,
4 inherited storage root (only for `*-inherited` roles), 5 hello, 0/1/2
`/dev/null`, >=6 closed. A role without a root closes fd 4; never let a
terminal, rc.d log pipe or activation socket reach a worker. The executable
path is frozen from `argv[0]`/`realpath` (absolute, regular, owner root/self,
no group/world write); never resolve it through `$PATH` or `/proc`.

A channel peer may have the worker's own uid or, for an unprivileged worker,
uid 0 (the delegating root core); the channel is an anonymous `socketpair`,
never a named socket. `ForbidProcessCreation()` is one-way and must be set
before the runtime pledge; every spawn helper consults it. Remaining
(`OPENBSD-SBX-11`): generalize the broker to router/data respawn with new
typed messages, and move the TUI/I2PControl sockets out of any storage-unveiled
root or prove `connect()` is denied. Do not claim global separation: the core
still owns transport sockets, most persistence and bootstrap keys.

## Linux backend hardening continuation (2026-10-26, static)

Linux `SO_PEERCRED` is the credential captured when the socket was created, not
the live sender. Never compare every frame against it after a worker drops to
`privsep.user`: the channel must carry an explicit `PeerExpectation` set by the
party that knows the topology. The core expects the worker uid/gid and the
direct child pid; a worker expects its own uid or uid 0 (the delegating root
core); an adopted broker socket is uid-bound and must have an empty receive
queue. The legacy creator comparison is only for raw transport tests.

Capability teardown belongs in the forked child. Two stages are required: while
still privileged set `PR_SET_NO_NEW_PRIVS` and clear the ambient and bounding
sets (keeping effective/permitted so `setgroups`/`setgid`/`setuid` still have
CAP_SETGID/CAP_SETUID); after the credential drop call `capset(0)` and verify
with `capget`; then exec. Doing the whole teardown only in the exec'ed worker is
a no-op because the calls return EPERM and must not be tolerated.
`RunWorker` re-asserts `no_new_privs` and an empty capability set before any
role reads a frame. Reset ignored signal dispositions to `SIG_DFL` in the child.

The storage seccomp profile denies the whole connection lifecycle (`connect`,
`bind`, `listen`, `accept*`, `sendto`) and process creation/execution, not only
`socket`/`socketpair`. Landlock handles `EXECUTE` but no worker rule grants it,
and `Storage` restricts reads as well as writes to the delegated root. Install
the socket/capability lockdown **before** the configure frame; Landlock (which
needs the delegated root) follows. An empty network namespace is best-effort in
the spawn child while `CAP_SYS_ADMIN` is available; seccomp is the mandatory
boundary, so never describe a namespace that was not created.

The frozen executable is checked at freeze time (regular, owner root/self, no
group/world write, non-writable parent) and its dev/inode/size are re-checked
immediately before `execve` on Linux. Only `*-inherited` storage roles and the
broker accept an inherited root; the root must be a directory owned by the
worker uid without group/world write, and fd 4 is closed for every other role.

Open (`PRIVSEP-031`): cgroup-v2 per-worker limits, a global admission cap,
`SupervisorStatus` over IPC, unified restart/stop budgets, broker reaping, a
deny-all log socket profile, and worker-side core-pid binding. Do not claim
global separation: the core still owns sockets, persistence and bootstrap keys.
Status: Implemented / static; Pending CI compilation; Pending CI tests.

## Windows multiprocess continuation (2026-10-26, static)

The Windows transport remains a message-mode Named Pipe (`PIPE_REJECT_REMOTE_CLIENTS`,
protected DACL, `FILE_FLAG_FIRST_PIPE_INSTANCE`, per-spawn random name). Do not
migrate it to `ncalrpc`/`ncacn_np`, MIDL stubs or any raw ALPC/`Nt*` port API:
`WIN-012` records the decision and its revisit trigger (a real cross-principal
or AppContainer administrative split, control plane only). No `\RPC Control\`,
`NtCreatePort`, `NtConnectPort`, `NtRequestWaitReplyPort` or undocumented
`ntdll` export may appear.

A Windows worker is bound to its spawner by the `WorkerHello` frame (protocol
v5): `u8 role | u8 nonce length (32) | nonce`, sent after `ConnectBound` to the
spawned parent PID/session. The server impersonates the client, checks user
SID, PID/session, AppContainer SID (when the role uses one) and the nonce, then
binds the role; only then does `WindowsChannel::Receive` apply the shared
registry. The nonce is on the command line and is not a secret from a same-user
process; the protected DACL plus PID/session/container binding are the primary
boundary. `Accept()` is test-only; production uses `AcceptBound`.

`privsep/WindowsIsolation.cpp` is the single role authority. Storage/log/
crypto/admin are low-privilege AppContainers with no `internetClient`; network
has `internetClient`/`privateNetworkClientServer` and no delegated write root;
the supervisor uses a restricted token because it spawns children. A role with
both an Internet capability and a write root is rejected. AppContainer
profiles (`openi2pd.<role>`) are durable and operator-owned; never delete one
automatically. The pipe DACL contains only the service user, SYSTEM and the
exact container SID; grant only the delegated root to the container SID and
never add Everyone, Authenticated Users or ALL APPLICATION PACKAGES. A
container role without a container, a container for a non-container role, or a
persistent-write role without a delegated root must fail closed; never fall
back silently to a restricted token.

Spawn uses a suspended process with `DETACHED_PROCESS` and delegates only
three inheritable NUL standard handles via the explicit handle list. This
uses `bInheritHandles=TRUE` with the allowlist. Spawn also uses a computed attribute
count, `PROC_THREAD_ATTRIBUTE_JOB_LIST` with a suspended fallback,
`PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES` plus the LPAC all-applications
opt-out, and Job Object memory/process/UI limits. Every failure terminates the
job/process and waits; `TerminateAndWait`/`Stop` terminate the Job Object;
`KILL_ON_JOB_CLOSE` is the backstop. `WindowsWorkerSupervisor` owns one role,
authenticates each generation, restarts under the shared 250 ms→30 s / 8-in-60 s
budget with a monotonic generation, and publishes `SupervisorStatus`. The
service must drain `Daemon.stop()` with non-zero wait hints and never report
STOPPED while the router runs.

A completed-during-cancel overlapped record must be delivered, not discarded;
a timed-out write closes the channel and is never retried on a new one. Open
(`WIN-013`): start the supervisor from the daemon/service, pass the delegated
root, surface status in TUI/Android, and implement the real Windows log/
storage/network role loops. Do not claim global separation: the core still owns
sockets, persistence and bootstrap keys.

## Android multiprocess and lifecycle continuation (2026-10-26, static)

Android grants `INTERNET` and SAF URI permissions per app UID, not per process.
A separate process of the same UID is a heap/crash/network-containment boundary,
not a privilege boundary; `isolatedProcess` loses both `INTERNET` and persisted
SAF grants and therefore cannot host the router or the SAF broker. Never claim
Android privilege separation. The SAF broker remains `:torrent_storage` (same
UID, non-exported, seccomp/no-new-privs); the Activity/ViewModel stay in the
default process. The `ANDROID-026` router/presentation split is implemented
statically with `:router` and a closed `IRouterControl` AIDL. Keep persisted
run state in the router process. Reject stale session generations and
never replay an ambiguous mutation after Binder death.

The router is owned by `RouterService`, never by an Activity: `stopWithTask`
is false, the run intent is persisted in `RouterRunState` (`run_phase`,
`graceful_deadline_epoch_ms`, `run_generation`, legacy `should_run` mirror), an
expired drain is terminal across `START_STICKY`/boot, a live drain re-arms the
remaining wall-clock delay only after the daemon reports started, and corrupt
deadlines are clamped or fail closed. `onTaskRemoved` keeps the daemon;
`onDestroy` removes callbacks already queued on its main handler, but SAF
work can still publish later (`ANDROID-035`). Some persisted transitions read
outside the write lock, so stale-state protection remains open (`ANDROID-033`).
The boot/package-replace receiver starts only from the persisted intent.

The SAF AIDL is version 4. Inbox review binds each one-shot selection
to the broker generation and live control endpoint. Keep provider
identifiers, child URIs and integrity digests in the broker. Re-read
and compare before releasing the approved document in bounded chunks.
`handshake()` returns a CSPRNG generation;
`openControl(generation)` issues a revocable endpoint in a synchronous
transaction. Capture the calling owner and endpoint at operation admission.
Oneway cancel checks the current endpoint, UID and exact operation ownership.
Retirement checks the current endpoint, UID and generation; Binder death
unfences replacement writers. Do not use a calling PID from a remote
oneway transaction.
`prepareExport` issues a one-shot owner-bound token consumed by
`openExport(token)`; `retire(generation)` is a one-shot fence; every root,
handle, operation and token is bound to the exact `(uid,pid)` that created it;
`cancel` is owner-scoped and `closeFile`/`revokeTree` require the owner.
Admission returns typed `0/false/null`, never an exception. A data operation
cancels its provider at 15 s; the broker process is fenced only at 30 s if the
same operation is still registered. No `ParcelFileDescriptor` crosses Binder.
Never delete a user-chosen export document automatically.

A native process claims exactly one role (`Router`/`StorageBroker`) before its
first router- or document-capable entry; `startDaemon`/SAF bridge require
`Router`, `restrictSafStorageProcess` claims `StorageBroker` and is
irreversible. A conflict returns `process-role-conflict` and never starts a
second router. The JNI string boundary never passes a null `jchar*` to
`NewString`, clears pending exceptions and deletes local refs on failure;
`stopDaemon` publishes a native stop token before any monitor and a start
returns `start-canceled`; SAF payloads are detached on the stop path and no JNI
may run from bridge/payload destructors. Open: `ANDROID-026` process death
coverage, helper-APK foreign-UID denial, provider-blocking >30 s and device/CheckJNI
evidence.

## I2PSnark scheduler, tracker and privacy continuation (2026-10-26, static)

Transport invariants are load-bearing: a per-request deadline
(`PEER_REQUEST_TIMEOUT`, 60 s) releases a stalled outbound block before the
95 s blanket keep-alive release, using the request's piece epoch so it cannot
resurrect a reset/recheck block; peer and torrent transfer counters charge the
actual block length (the final block is short); an idle peer rate halves after
one `PEER_RATE_DECAY_INTERVAL` (30 s) and zeroes after two. Per-file progress
counts a piece only when it is complete, verified and not saving, matching
promotion and HAVE/serving withholding. A failed payload write must publish
`eTorrentErrorFilesystem` (the disk worker may set the atomic error) and only a
later verified write clears it; announce/serving stay suppressed meanwhile.
Corrupt-peer charging is best-effort: only the connection whose applied block
completes a mismatching piece is charged, the table is bounded (64) and
in-memory, and three charges disconnect it; never turn this into a persisted
ban or claim Java-equivalent peer blame.

Tracker dispatch must never overwrite the bounded failure ladder with the
advertised interval. HTTP announces are single-flight per `(torrent, slot)`,
capped at 16, and one deadline covers both the write and the response read;
every completion, stop, remove and reannounce retires the admission and closes
the stream. Registry slots are reference counted, reused lowest-free-first and
never renumbered (torrent statistics are slot-keyed); configured common slots
are never recycled. BEP 15 announces stay outside that HTTP registry and keep
their transaction table. BEP 12 ordered tiers/shuffling remain a deliberate
open item: do not change the default announce behavior without a verified Java
comparison.

When metadata reveals a private swarm, the DHT must purge served peers, our
rendezvous identity, issued tokens and outstanding `get_peers` queries, and a
bounded private-hash set must refuse later inbound `get_peers`/`announce_peer`;
a removed private hash stays unservable. Never reintroduce public DHT, DNS,
clearnet trackers or peer fallback.

`TORRENT-REMOVE-ALL <tunnel-index> [files]` is the session-wide removal verb;
the only accepted option is the exact token `files`. `TORRENT-COMMENT-UNHIDE`
must remain in both the request-type and torrent-id parse branches. Android's
JNI torrent-command allowlist must admit every typed verb the Java UI can
build (including start/stop/reannounce and their bulk variants and remove-all);
a closed allowlist that silently rejects a UI verb is a defect. The Android
creation-tracker validator is creation-scoped: it must not require an engine
torrent id, and it must keep the I2P-only URL/control-character rules.

Prepared regressions are `test-torrents-scheduler`,
`test-torrents-tracker-dispatch` and the extended `test-tui-protocol`; none is
executed. Durable magnet/session recovery, BEP 12 tiers, endgame/CANCEL,
unchoke/upload-slot policy, session/torrent bandwidth limits, per-file recheck
and typed torrent results/truncation flags remain open (`SNARK-012`).

## BitTorrent DHT/PEX hardening continuation (2026-10-26, static)

All BitTorrent discovery remains I2P-only: 32-byte destination hashes,
repliable I2P datagrams and `i2p_pex`/`i2p_dht`; never public UDP Kademlia, DNS
or clearnet trackers/peers.

DHT datagrams arrive on the network thread. Repliable frames must be copied
into the bounded DHT incoming queue and parsed on the tunnel service thread;
raw frames must be copied and posted by `TorrentsTunnel` before
`HandleRawDatagram` runs. Never parse, reply or mutate routing/query/token
state on the network thread. The raw path has no sender identity, so it is
protected by a global fixed-window budget (1024/60 s) and must never answer a
malformed frame; the repliable path keeps its per-origin limiter.

Issued tokens are eight CSPRNG bytes in a bounded FIFO store with a 16-token
per-node quota, bound to node ID, destination, info hash, query port and a
600 s lifetime. Never reintroduce a global linear eviction that lets one
destination flush every honest token. The routing table admits at most two
node IDs per destination, because only six node-ID bytes are bound to the peer
and port. A DHT port is always 1..65534 so `rport` cannot wrap. Error replies
mark the target node failed before advancing a lookup; a reply carrying both
`values` and `nodes` consumes both. Periodic state saves are single-flight and
must use the delegated worker without a parent-IO fallback when enabled.

The KRPC envelope decoder is side-effect free and shared by both receive paths:
exactly one consumed top-level dictionary, unique keys, `y` of `q`/`r`/`e`,
`t` 1..16 bytes, exactly one `a`/`r`, closed envelope except optional BEP 5
`v`. A repeated BEP 10 handshake is rejected, extension IDs stay write-once,
`reqq` is clamped as a signed value, `v` is bounded, and a valid private
torrent omits `metadata_size` entirely. Do not call a peer a seed on an empty
or unreceived bitfield: require the bitfield-received flag. `i2p_dht` hints
require an established authenticated identity; a present-but-unrelated `rport`
is tolerated for Java interop while `port` stays bounded.

PEX `added` is concatenated 32-byte destination hashes with no `added.f` or
`dropped`; decoding is bounded and pure. PEX/DHT candidates enter a bounded
per-torrent table (256 entries; PEX 30 min / DHT 3 h TTL; 30 s→900 s retry
backoff; four failures; 100 candidates/60 s per origin) and are drained on the
service tick. The table is purged on stop/remove/private transition and a
connected candidate leaves the table. Tracker-origin peers are not subject to
that budget.

Prepared: `test-torrents-dht-protocol`, `test-torrents-pex`,
`fuzz-torrents-krpc`, `fuzz-torrents-extensions`. Open: BEP 5 announce
`port`/`implied_port` (needs a Java reference check), BEP 12 ordered tiers,
Java/native differential fixtures, live churn, persisted-peer bans and
OS-separated DHT persistence. Do not claim Java interoperability from parser
vectors.

## I2PSnark comments/ratings continuation (2026-10-26, static)

The `ut_comment` wire stays exactly as documented: `msg_type` 0 request with
optional `num` and a `filter` hint, `msg_type` 1 reply with a `comments` list
of `owner`/`text`/`like`/`timestamp`, where timestamp is a nonnegative age in
seconds. Never invent fields or treat the author label as authenticated. A
`filter` is an ignored hint of 0..64 bytes; TAB is normalized to a space; other
C0/DEL/C1 controls remain rejected for terminal safety. A private torrent never
advertises, requests, replies or persists exchange, and comments stay disabled
by default.

Dedupe uses a normalized key over owner and text: trim/collapse ASCII
whitespace and remove U+200B/U+200C/U+200D/U+FEFF, while storing the original
text. Ratings are immutable for a normalized pair; never merge or replace a
stored rating on replay. Anonymous entries have a separate visible quota and
must not bypass the per-pseudonym cap. Only entries not already stored are
charged to the per-connection (40/min) and per-torrent (80/min) admitted-entry
windows; local operator adds bypass those peer budgets but remain bounded by
the store.

A local add/hide changes the store revision and may refresh a connection after
a 10 s floor; the periodic cadence remains 600 s. Every content-changing hide,
unhide or hidden-trim must bump the revision so the coalesced admin-state
writer schedules a save; a no-op hide must not. A future persisted timestamp is
clamped to the local clock instead of rejecting the whole state (which would
lose priorities and the stopped flag); negative/structurally invalid state is
still rejected atomically.

Comment moderation is local-only and hide-based; hidden text is retained for
dedupe and shown in the admin UI. `TORRENT-DETAIL <tunnel> <id> [offset]
[limit]` pages the retained store (offset 0..255, limit 1..16) and reports
`comments.offset/count/total/visible/hidden/local/truncated`; the default
response is the newest 16 records. TUI uses `[`/`]`, aged timestamps, bidi
control stripping (U+202A..U+202E, U+2066..U+2069) and `[y/N]` confirmation
before hide/unhide. Android pages with age/local markers and must not silently
drop an action while busy. Do not log comment text, owner labels, keys or
identities; labels are user-supplied pseudonyms.

Prepared regressions: extended `test-torrents-comments`,
`test-torrents-state`, `test-tui-protocol` and `TorrentControlTest`. Open:
Java differential `CommentSet`/dedupe parity, normalized rating updates,
whitespace policy confirmation, TUI catalog translations (`I18N-004`) and
device moderation tests. No interoperability claim follows from codec tests.

## Android SAF payload completion continuation (2026-10-26, static)

Every payload operation stays behind the selected `TorrentPayloadStorage`
capability. Never fall back to an app-private POSIX path after SAF or worker
selection, and never let a peer-supplied name grant document authority. Native
relative-path validation is necessary but not sufficient: the Java broker keeps
the final traversal/display-name/identity check.

At startup, SAF documents are probed by opening the exact final name with
`create=false` and closing it (`TorrentFile::ProbePayload`); an absent, deleted
or revoked document is reported as missing without an error log. Only files
that answered the exact-size probe are marked present, and the bounded
verification chain hashes pieces fully backed by them. Zero-length documents
are never opened. A piece spanning a missing document stays downloadable; do
not mark every SAF file present or trust the persisted resume bitfield for
document storage. A POSIX final-name file opened read-only for seeding must be
closed and reopened writable if invalidation forces a re-download.

The SAF broker watchdog is armed only after an operation owns `ioLock`: a
queued operation must not be cancelled or process-fenced because a sibling
stalled inside a provider. Admission, owner `(uid,pid)` binding, the 15 s
cancel followed by the 30 s process fence for the same registered operation,
and generation-fenced retirement are unchanged. Client bind retries are
bounded (6 attempts, 250 ms→10 s); a successful connection clears the exhausted
latch, but the attempt budget is restored only after a 30 s stable binding.
`initialize`, an explicit tree selection and a status refresh may re-arm at
most once per stability window; a permanently broken policy must not spawn and
kill a broker forever.

No-seek/pipe providers and short writes fail closed without staging. Deleted
documents, same-length replacement, revoked grants and broker death are
recovery inputs, not reasons to close the whole broker for unrelated handles.
Instrumentation fixtures are bounded, app-private and in-process: nested
multi-file tree, zero-length document, deleted/revoked/same-length-replaced,
no-seek/socket, read-only write failure and post-retire rebind. Device runs
remain the evidence for provider behavior; do not claim them from static tests.

## Android Java 25/ART/JNI modernization continuation (2026-10-26, static)

Java 25 is the real source and class-file target (`sourceCompatibility`/
`targetCompatibility` 25, exact JDK 25 toolchain). Never lower it to 17/21 to
appease a tool. Source-language features (records, sealed types, type-pattern
switches, text blocks) are compiled to class-file 69; **D8 must desugar** the
record superclass/`ObjectMethods`, `SwitchBootstraps.typeSwitch` and
`MatchException` for minSdk 29. A successful `javac` is not ART evidence, and a
dex target is not an API check.

The Android classpath still resolves JDK 25 platform classes. Keep API-30+/33+
`java.util`/`java.lang`/`Stream`/`String` conveniences and every virtual-thread,
structured-concurrency, scoped-value, FFM, class-file or PEM/KDF API out of
`src/main` and `androidTest` (unit tests under `src/test` run on the build JDK
and are exempt). On AGP 9.4.1 the Java-only app disables Kotlin tasks
through the module DSL (`enableKotlin = false`). Keep the Java 25 target
when updating the plugin. Core-library desugaring stays disabled; it cannot
provide Java 25 platform APIs.

Every Java `native` declaration must have a matching checked-in header
declaration and `Java_*` definition; `android/tools/check-android-jni-symbols.pl`
runs in the manual Android job. JNI entry points must use `noexcept` consistently
in header and definition, release `GetStringChars` through an RAII owner, clear
pending exceptions on every fallback, and never retain an Activity/Listener.
The SAF bridge is one process-lifetime global class reference; reuse it across
daemon restarts and free a candidate global ref on failed installation, while
keeping an old bridge alive for payloads if the class identity changes.

Prepared gates: all nested probe classes dexed at `--min-api 29`, DEX 039,
absence of record/type-switch bootstraps in the packaged DEX, JNI symbol parity,
exact Java-25 pins and an API denylist. Real AGP-selected D8/R8, Lint major-69,
platform-37 resolution, API-29 device execution and R8-minified behaviour remain
manual CI/device evidence. Do not claim Java 25 runtime compatibility from the
source build alone.

## Android native GUI continuation (2026-10-26, static)

The native GUI is Material 3 Views/XML plus three programmatic screens
(torrents, address book, runtime administration). Never create a screen-local
`MaterialButton` or a hard-coded dp inset: `UiFactory.button` provides the 48dp
minimum target and logical padding, `UiFactory.scrollingColumn` provides the
centred `MaxWidthLinearLayout` column (840dp, 1000dp at `w600dp`) and
`UiFactory.applyRowSemantics` provides one-utterance content/state semantics.
A new programmatic screen must use them and must not reintroduce a fixed
`16 * density` inset.

I2PSnark snapshots are decoded through the bounded `TorrentRow` record. A
non-numeric torrent id is rejected, a malformed hash or magnet is dropped and
counters/percent are clamped. Do not concatenate raw snapshot map lookups in a
fragment, and keep the actions dialog titled with the torrent name so a verb
cannot be applied to the wrong row.

SAF grant authority belongs to `RouterService`:
`selectPayloadTree`/`detachPayload` run on `safWorker` and deliver a typed
boolean on the main thread. Never call `TorrentSafStorage.select`/`detach` from
an ActivityResult or row callback; both commit the grant map and may round-trip
to the provider. A fragment must ignore a late result through its generation
check.

Navigation stays single-activity and tab-coherent: secondary destinations
(logs, about, I2PSnark, address book, runtime administration) are entries, not
tabs, and are hidden while a detail is open. `showDestination` must hide every
known fragment tag. The foreground notification offers exactly one drain action
chosen from the lifecycle state (Graceful stop vs Cancel graceful stop) with
`setOnlyAlertOnce`; the graceful countdown is not an accessibility live region.

The manual API 29 UI lane is the opt-in `android_ui` workflow_dispatch input
(`android-ui` job): x86_64 vcpkg/NDK build, sdkmanager/avdmanager emulator,
`connectedDebugAndroidTest`, report assertion and logcat capture. It is
Prepared / not executed. A default dispatch stays arm64-only. Do not claim
device, TalkBack, tablet or visual validation until that lane or a real device
run passes.

## Internationalization continuation (2026-10-26, static)

English is the source catalog and the fallback; Spanish, Russian and Simplified
Chinese (`zh-Hans`) ship as complete translations. The native catalogs live in
`i18n/{English,Spanish,Russian,ChineseSimplified}.cpp` and are keyed by the
exact English source string (including trailing spaces and printf
conversions). Android uses `values`, `values-es`, `values-ru` and
`values-zh-rCN`. Traditional Chinese is not shipped and must fall back to
English rather than display Simplified text.

`i18n/check-i18n-catalogs.pl` is the native contract and runs from
`i18n-static`. It enforces es/ru/zh key-set parity, placeholder and
trailing-space parity, UTF-8/BOM/CRLF hygiene, plural-form arity (es two, ru
three, zh one), rejects translated configuration/protocol identifiers and
requires every `tr`, `SetStatus` and `BeginPrompt` literal to exist. C++
concatenates adjacent literals before lookup, so a multi-line argument is one
key, never its first fragment. Add the full argument when translating.

Translate at the owning boundary: `SetStatus` and `BeginPrompt` translate their
input, and `PutLine` is only a last-resort whole-line fallback (it never sees
the `"> "`/`"! "` status prefix). A confirmation hint must match the parser:
the catalogs advertise `[s/N]` and `[д/Н]`, so `IsAffirmative` accepts
`s/sí/д/да` as well as `y/yes`. Measure labels with `DisplayWidth` (wcwidth
columns), never byte length; fit the status/NetDb label column to 26 cells.

Plural lookup is keyed by the English plural text (`ntr("node", "nodes", n)`)
and the catalogs supply the language forms. Never concatenate a count with an
English plural in a translated sentence; use `ntr` (native) or `<plurals>`/
`getQuantityString` (Android). Android placeholders are positional
(`%1$s`), and every plural category the language needs must exist.

Never translate protocol verbs, IPC verbs, field names, config keys, log
levels/tokens, torrent/lease-set status wire values, peer flags, `NTCP2`/
`SSU2`/`SAM`/`I2CP`/`I2PSnark` identifiers, hashes, URLs or magnet links.
Torrent status may be localized for display only through a mapping that leaves
the wire token untouched. CLI machine-readable output and `--help`/usage prose
stay English; `autoconf_i2pd` and interactive user-facing prompts use the
shared catalogs. Standalone tools resolve `LC_ALL`/`LC_MESSAGES`/`LANG` on
first translation.

`android/tools/check-android-locales.pl` additionally enforces plural arity
and placeholders, positional formatting, catalog parity and test-source
references. User-visible validation messages use resource ids (for example
`TorrentControl.UserMessageException`), never hardcoded English. Android has no
virtual threads or JDK 25 APIs in translatable paths.

## Auxiliary tool integration continuation (2026-10-26, static)

Destination key files are written only through `tools/common/keys.hpp`
(`SecureBuffer` + `SavePrivateKeys` over `fs::AtomicWritePrivate`); never open
a key path with `O_TRUNC` or `ofstream`. Loading requires the parser to consume
every byte. A tool whose output may name its own input must call `SameFile`
and refuse. Key bytes, 0600 mode and the I2P base64/key layout are unchanged.

One `CryptoGuard` from `tools/common/crypto.hpp` owns the crypto lifetime; do
not add another local guard or manual `InitCrypto`/`TerminateCrypto` pair.
Key generation uses the core `i2p::crypto::X25519Keys`, which fails closed on
all-zero material. Numeric options use `ParseBounded` rather than a local
`from_chars` block.

Tool linkage is `libi2pd` only; `autoconf_i2pd` additionally links
`libi2pdlang`. No tool includes a `libi2pdclient` header, so the client graph
(including Boost.JSON/URL) must not be linked into the Tools component. The
getopt compatibility source is Windows-only and has a host regression built
with `I2PD_TOOLS_GETOPT_TEST`.

The tool inventory is one contract: `tools/CMakeLists.txt`, `docs/mkdocs.yml`,
`debian/i2pd.install`, both RPM specs and the manual workflow loop must name the
same executables. `tests/check-tools-inventory.cmake` is compile-free and runs
in the static job; update all five lists and the per-tool page together. The
imported manifest is `contrib/upstream/tools-files.txt`; fork-only files
(including the Perl `i2pdctl` rewrite) are documented in
`docs/tools/provenance.md`, not listed as upstream imports.

CLI contracts are tested: explicit help exits 0 on stdout, invalid usage and
runtime errors go to stderr with a documented non-zero code, protocol/data
output stays on stdout, and a step file is exactly one LF-terminated record.
`tools-cli` and `tools-getopt` are the focused regressions; `tools-smoke` and
`tools-regressions` remain the broad lanes. Never translate protocol verbs,
config keys, machine output or registration records.

Interoperable formats stay pinned: destination key layout, I2P base64, the
`name=destination#!sig=` registration grammar, RouterInfo rendering and
firewall rule text. The root POSIX Make front-end only invokes CMake/Ninja; no
GNU make is required, and no submodule or configure-time download is
reintroduced.

## Documentation and identity consolidation (2026-10-26, static)

Licensing is explicit: project code and imported documentation are
BSD-3-Clause (`LICENSE`, `android/LICENSE`, `docs/LICENSE`);
`docs/file-headers.md` and `docs/torrent/snark-compatibility.md` are also
BSD-3-Clause; `tools/LICENSE` preserves the upstream BSD text and its empty
holder/`i2pd-reseed` clause. `NOTICE` is the single inventory and must be
installed by CMake (`Documentation`), Debian and both RPM specs. The Windows
resource `LegalCopyright` must name both PurpleI2P and the fork holder.
`tests/check-legal-metadata.cmake` pins the holders, SPDX lines, NOTICE,
BSD scope and install parity; never drop the inherited holders.

`docs/i18n.md` is the single four-language policy: native/config
`en`/`es`/`ru`/`zh-Hans`, Android `en`/`es`/`ru`/`zh-CN`, English fallback,
`zh-TW`/`zh-Hant` English fallback, plural arity (es 2, ru 3, native zh 1;
Android uses locale-specific categories including Spanish `many` and
Chinese `other` only), the translated/identifier boundary and the
English-only documentation/store-metadata rule. README, `docs/index.md` and the
configuration table must link it. `check-i18n.cmake` pins the tags and links.

The official identity is `openi2pd` with the canonical `assets/branding/` mark
and palette; `docs/assets/branding/` is a byte-identical MkDocs mirror and must
move with it. `open-i2pd` is a frozen technical spelling (syslog identity,
Android data directory, Windows installer identity, legacy artwork filename),
not a product name. Do not replace the mark or palette; keep technical
identifiers (`i2pd`, `i2pd-tui`, `i2pdctl`, paths, service/package names,
Android application ID) unchanged.

Documentation is Markdown/MkDocs-compatible and English-only. The IPC pages
must state the current protocol version (`PROTOCOL_VERSION = 8`, including
the per-type minimum-version floors), per-type registry ceilings, descriptor
3/4/5, the 25-byte child-written `WorkerHello`, cancellation/generation
fencing and the canonical TUI/torrent verbs. Keep one H1 per page, tag code fences, link the
IPC/C++23/I2PSnark/Android/OpenBSD/packaging guides, and run
`check-doc-links.pl`/`check-doc-nav.pl`/`validate-branding.pl` plus
`check-legal-metadata.cmake`, `check-upstream-pins.cmake` and
`check-i18n.cmake` in the manual static job. Upstream pins live in
`contrib/upstream/sync.sh`, `docs/upstream-sync.md`, `docs/tools/provenance.md`
and `tests/interop/*`; keep them equal.

## Service-definition consolidation (2026-10-26, static)

Service managers signal the main router process; the daemon performs the
ordered stop (close listeners, stop client/router/transit, flush NetDb, join
IPC workers). systemd must keep `KillMode=mixed` so `SIGINT` reaches only the
main PID and `SIGKILL` reaches the cgroup at the deadline. Do not switch to a
cgroup-wide stop signal: it bypasses the worker ordering and can interrupt a
storage write. Shepherd's `make-kill-destructor` necessarily signals the
process group; document that limitation instead of claiming a main-only drain.

The stop budget is 600 s of transit draining plus a 60 s shutdown margin:
`TimeoutStopSec=660` (systemd), `retry=SIGINT/660` (OpenRC with
`stopsig=SIGINT`), `timeout-kill 660000`/`timeout-finish 10000` (s6/s6-rc),
`daemon_timeout=660` with `rc_stop_signal=INT` (OpenBSD rc.d) and
`stop-timeout = 660` (dinit/Upstart/Shepherd). `SIGINT` drains and then stops;
`SIGTERM` is the prompt ordered stop. runit has no per-service timeout or
`down-signal`; keep `SIGTERM` there and never ship a `down-signal` file for
runsv. Do not claim readiness: no definition uses `sd_notify`, `READY=1` or a
`notification-fd` file, and `rc_bg=YES`/`sysvinit`/Shepherd start actions do
not prove router readiness.

`SyslogIdentifier=open-i2pd` is a frozen journal-filter identifier, not the
product name (`openi2pd`). The systemd unit owns `StateDirectory`,
`RuntimeDirectory` and `LogsDirectory`; the packaged `ExecStart` passes
`--log=stdout`, so file logging also requires an `ExecStart` override.
`LogsDirectory` makes the default file-log path writable under
`ProtectSystem=strict`; tmpfiles mirrors the same modes. Debian
`i2pd.service`/`i2pd.init` are symlinks to the canonical `contrib/` files.
OpenBSD rc.d sets `rc_stop_signal=INT` and `daemon_timeout=660`; its port
template must install `share/examples/etc/...` and `share/examples/var/i2pd`
because `@sample <absolute path>` resolves under `share/examples/`, keep
service configuration root-owned, and ship `LICENSE`/`NOTICE`/tools licence.

`SIGABRT` must keep its default disposition: an abort is a crash (exit
`128+SIGABRT`) and must never be converted into a clean `SIGINT`/`SIGTERM`
shutdown. An unhandled exception from `init`/`start`/`run`/`stop` exits `1`
without printing configuration operands. `tests/check-services.cmake` pins the
unit/script contracts, argv parity between s6 and s6-rc, exact `down-signal`/
`timeout-kill`/`timeout-finish` values and the documentation matrix; the manual
packaging workflow installs every selected `Service` component without
building the router. All of this remains static until that workflow passes.

## Packaging consolidation (2026-10-26, static)

CMake owns the distribution payload. `Documentation` installs `ChangeLog`,
`LICENSE`, `NOTICE`, `README.md`, `LICENSE.i2pd-tools` (renamed from
`tools/LICENSE`) and the filtered `docs/` and `assets/branding` trees. The
standalone `CC-BY-SA-4.0` notice file is not part of the repository or
distribution; project documentation is BSD-3-Clause and SPDX declarations
match that license.
Man pages belong to the binary component:
`i2pd.1` to `Runtime`, `i2pd-tui.1` to `Tui`, `i2pdctl.1` to `Tools`; they must
not disappear when `I2PD_INSTALL_DOCS=OFF`. A service manager with
`I2PD_INSTALL_CONFIG=OFF` is a configure error because every packaged unit
reads `/etc/i2pd/i2pd.conf`.

Debian `*.install` entries are resolved in the current directory before
`debian/tmp`. Never list `docs` or `assets/branding`; list the installed
`usr/share/doc/i2pd/...` and `usr/share/man/...` paths so CMake filtering is
preserved. `dh_missing --fail-missing` is the guard. `i2pd-tui` declares
`Breaks`/`Replaces: i2pd (<< 2.61.0-3)` for the moved binary. Debian loads the
AppArmor profile through `dh_apparmor` (the profile needs `mixr` for the
privsep worker re-exec, `flags=(attach_disconnected)`, log and socket rules),
installs `debian/i2pd.sysusers`, and runs `debian/i2pd.preinst` to move a real
`/var/lib/i2pd/certificates` directory to `.dpkg-old` before the compatibility
symlink is unpacked. `postinst` repairs only a root-owned, otherwise empty
state/log directory created by that link; it must never reset administrator
modes, and `postrm` removes data only on purge.

The OpenBSD port uses `WRKSRC=${WRKDIST}/build` with a separate `WRKBUILD`,
pins `-DI2PD_OPENSSL_EXPECT=LibreSSL`, ships `share/examples/var/i2pd` with
`subscriptions.txt`, binds `_i2pd` to login class `i2pd` in `@newuser`, and
relies on CMake for man pages. `@sample <absolute path>` resolves under
`share/examples/<absolute path>`; keep the mirrored trees exact. RPM `%doc`
copies by basename, so install `LICENSE.i2pd-tools` and `README.i2pd-tools`
explicitly; every installed desktop/icon path must appear in `%files`. The
static Debian package keeps only the certificate compatibility link. Do not
create a separate tools package without a migration decision: the tools share
the router libraries and `i2pdctl` is the primary administrative client. All
of this remains static until the manual packaging workflow passes.

## Test integration (2026-10-26, static)

Every C++ test built by `tests/CMakeLists.txt` is registered through
`i2pd_add_test()` with a label and an explicit `TIMEOUT`: 120 s normally and
300 s when any sanitizer option is enabled. The `tools/tests` host checks and
the opt-in `fuzz-smoke-*` entries use direct `add_test()` calls and register
their own timeout/labels. Forked sandbox/credential/storage-worker tests are `RUN_SERIAL`;
the remaining fixed-`/tmp` tests share the `openi2pd-fixed-tmp` resource lock so
`ctest -j` is safe. A new test must state its label, timeout and
parallel-safety decision. `-UNDEBUG` is mandatory for every assert-based
executable, including `test-tools-getopt` and libFuzzer harnesses built with
`RelWithDebInfo`.

Every C++ test target created by `i2pd_add_test()` also links
`tests/log-support.cpp`, which installs a synchronous diagnostic sink on the
product logger so its records are written to stderr as they happen. An
`assert()` abort skips the ring dump and any final callback, so this echo is
the only reliable way for a failed test to explain itself in CTest:
`test-log-diagnostic-sink` pins the sink contract and
`tests/check-build-system.cmake` pins the linkage. `OPENI2PD_TEST_LOG_LEVEL`
selects the level (default `info`). Fuzz targets are excluded because
per-input stderr output would dominate their throughput. The sink must never
throw, call `LogPrint()` or retain its `string_view`, and it must not run
while a logger mutex is held.

Every executing CTest call in a workflow uses `-j` where safe,
`--no-tests=error` and `--output-junit`; the JUnit/`Testing` evidence is
uploaded. A skipped stub returns 77 with a registered `SKIP_RETURN_CODE`; it
must never print `skip:` and return 0. Do not use `continue-on-error` to hide a
failing test, and do not treat an empty CTest selection as success.

Every workflow remains manual-only: `workflow_dispatch` entry workflows,
including `agent-maintenance.yml`, and dedicated `reusable-*.yml`
`workflow_call` workflows referenced only by them. Automatic triggers and
`secrets: inherit` are forbidden. `tools/scripts/check-workflows.pl` is the
compile-free guard (CTest `workflow-static` and the `skills-static` job): it
rejects unsupported triggers, `continue-on-error`, and any executing ctest
line without `--no-tests=error`/`--output-junit`.

The fuzzer inventory is a four-way contract: `tests/fuzz/*.cpp`,
`tests/CMakeLists.txt`, `.github/workflows/validation.yml` and `docs/testing.md`
(enforced by `check-build-system.cmake`). Fifteen targets are current; each has
checked-in `tests/fuzz/corpus/<target>/` seeds (<=64 KiB, non-secret), a
per-target `-max_len`/`-artifact_prefix` in CTest and a global manual-workflow
cap. The sanitizer matrix is ASan+UBSan, UBSan-only and TSan. Android
Gradle/JVM and instrumentation tests remain outside CTest; the manual
`android_ui` lane is the only device executor. Static review never proves a
workflow, sanitizer, fuzzer, Gradle or device result for unpublished local
changes.

## Static compile/link audit continuation (2026-10-26)

The `TEST-037` static pass corrected two `privsep/RouterStorage.cpp` compile
barriers: its local descriptor owner now implements the invoked `Release()`
operation, and the request path uses `ReceiveWithFd()` before inspecting the
`ReceivedMessage` descriptor and nested message. Public and inline headers
must continue to include their own standard declarations; this pass added the
missing direct includes for crypto, NTCP2/SSU2, streaming, tunnel endpoints,
torrents and TUI consumers. Android JNI/AIDL/resources and the explicit CMake
graph had no additional demonstrated source defect. All compilation and tests
remain pending manual CI; this entry records static inspection only.

## Latest workflow and compile/link follow-up (2026-10-26, static)

Read-only `gh` triage of the `a2b8dc48` and `b9cbdaa8` manual batches is
complete. The `b9cbdaa8` batch was cancelled after several failures; cancelled
jobs are not evidence for the rest of the matrix. Confirmed corrections are
recorded in `CI-002` and `PROGRESS.md`: the BOB const-socket peer check, Win32
token-enumerator shadowing in `privsep/WindowsIpc.cpp`, the `size_t`
`ParseList`/`ParseDictionary` returns, explicit `Mapping` assignment, the i18n
checker capture reset, the invalid CMake escapes in the static tests, the
removed Alpine `miniupnpc-static` package, the stale `i2pdctl` diagnostic
expectation, the OpenBSD `imsg_get`/`imsgbuf_get` probe, `_GNU_SOURCE` for IPC
credentials, direct standard/OpenSSL includes, the `OPENSSL_PQ 0` fallback,
the NTCP2 SipHash provider parameter, the SSU2 PeerTest null guard and the
Android status/internal-storage/reseed/dimension contracts. Keep those static
contracts in the owning checkers; they remain Pending CI compilation and
Pending CI tests until a manual run passes. No compiler, configure, CTest,
Gradle, package, validator, workflow, commit or push was performed for this
follow-up.

## CI-driven compile fixes (`88ac1e92`, 2026-10-26, static)

The first manual batches for `88ac1e92` were read with `gh` (runs 40411690766,
40411699490, 40411695544, 40411703834 and 40411709057). The detailed inventory
is `docs/ci/COMPILATION-ERRORS.md` (CE-001..CE-008); `BUILD-021` tracks the
corrections. The load-bearing lessons are:

- `libi2pd_client/HTTPProxy.cpp` is `i2p::proxy`; client types such as
  `I2PTunnelHTTPHeader` need explicit `i2p::client::` qualification. A
  compile-free checker now pins the form.
- Boost.Asio has no `ip::address::to_string(error_code&)` and
  `basic_waitable_timer` has no `cancel(error_code&)` on the supported range.
  Use `i2p::util::net::FormatAddress`/`FormatEndpoint` and `cancel()`.
- `privsep/Worker.h` is parsed by the Windows daemon. `ChildProcess` is
  POSIX-only; use `worker_pid_t` (`int` on Windows) and guard `<sys/types.h>`.
- A static link probe must order dependent archives (`libssl` before
  `libcrypto`), restore `CMAKE_REQUIRED_*`/`CMAKE_TRY_COMPILE_TARGET_TYPE`,
  and not leave later checks in archive-only mode.
- The source-docs lane must create the gitignored
  `docs/generated/source-api` before Doxygen; bare `shellcheck -s sh` treats a
  compatibility helper's SC2317/SC2329 as failure.

The `b8c6473e` follow-up (`BUILD-023`, CE-009..CE-013) adds: the X509 helper
must use const `X509_NAME_ENTRY`/`ASN1_STRING` accessors on OpenSSL 4/LibreSSL;
`LoadPrivateKeys` is `i2p::tools::LoadPrivateKeys`; a `std::string_view`
returned by `ReseedPhaseToken` needs direct `std::string` initialization;
Doxygen comment placeholders are escaped as `&lt;...&gt;` under
`WARN_AS_ERROR`; and the generic `LogPrint` excludes Asio address/endpoint
types so they use `FormatAddress`/`FormatEndpoint` instead of Boost's POSIX
`strcat` scope-ID path.

`BUILD-022` also removes the warning classes visible in the same logs:
nested comment openers, unused captures/helpers, a hidden virtual `Start`, the
OpenSSL 4 `X509_NAME_get_text_by_NID` deprecation (bounded
`i2p::crypto::GetX509NameTextByNID`), Windows CRT deprecations
(`_dupenv_s`/`_wsopen_s`/`generic_category`), and MSVC narrowing/shadowing/
unused-parameter diagnostics. Do not suppress the CRT warning family with
`_CRT_SECURE_NO_WARNINGS`; fix the call or bound the conversion.

These are static corrections only. Do not claim CI validation or a
warning-free build until a new manual dispatch on the corrected revision
passes; no compiler, configure, CTest, Gradle, Doxygen, package, workflow,
commit or push was performed for this note.

## Third CI compile and validation pass (`0da3aed0`, 2026-10-27, static)

The current published SHA was reviewed first through GitHub CLI: runs
40419430023 (Linux/Android), 40419433360 (Windows), 40419436959 (OpenBSD),
40419440596 (Fuzzing) and 40419444535 (Packaging/service validation). The
run-by-run evidence and obsolete diagnostics are in
`docs/ci/COMPILATION-ERRORS.md` CE-014..CE-021. Corrected locally: read-only
X.509 helper constness; test-fixture insertion into `variables_map`; Windows
IPC request/reply direction and restart-uptime assertions; Android opaque
tunnel-name parity; Doxygen parameter docs; ShellCheck SC2015; static-PIE
verification wording; Debian package-specific Lintian override ownership.
Earlier `Crypto.h` child-constness, b33offlinekeys namespace and JNI
`string_view` errors are obsolete by later source revisions. No current
protocol-specific or CMake configure/link root failure was observed; early
compile stops leave later Linux targets unverified. State: Implemented / static;
Pending CI compilation; Pending CI tests. No compile, link, configure, test,
Gradle, Doxygen, ShellCheck, Lintian or packaging command was run locally.

## Fourth CI batch and test/runtime inventories (`00929cd1`, 2026-10-31, static)

Runs 41229374061 (Linux/Android), 41229377388 (OpenBSD), 41229371203
(Windows), 41229380998 (Fuzzing, success) and 41229383879 (Packaging) were
read with `gh`. `BUILD-030` and CE-048..CE-054 record the corrections:
`Destination.h`/`i2p::client` import for the shared dispatch test; Windows IPC
max-payload test direction corrected to core-to-worker (the channel already
allowed the core-side `Error`); Windows supervisor root validation before
AppContainer creation; realistic `netDb` state for the Debian remove/purge
fixture; `FormatAddress` instead of direct Asio `to_string` to avoid the
OpenBSD `strcat` linker path; and an AGP-cache-independent Android R8 probe.

The inventories now separate compile, warning, runtime, test and regression
evidence in `docs/ci/`. A Windows MSVC fail-fast assertion is a test diagnosis,
not a crash to suppress; a package-remove fixture must use a realistic
subdirectory that dpkg does not prune. A jobs that stops at compile time is
not evidence for skipped targets. No compiler, CTest, Gradle, Doxygen, package
or workflow was run for this note.

## Fifth CI batch: first executed test suites (`63c42ca4`, 2026-10-31, static)

Runs 41232673150 (Linux/Android), 41232676139 (Windows), 41232678782
(OpenBSD), 41232681811 (Fuzzing, success) and 41232685065 (Packaging) were
read with `gh`. CE-055..CE-064 and TF-001..TF-035 in `docs/ci/` record the
evidence. This is the first batch that executed most of the suites added by
the static continuations, and it exposed defects that no compiler could catch.

Load-bearing lessons:

- `Transports::SendMessage`/`SendMessages` must not dereference `m_Service`
  before `Start()`; the online flag defaults to true, so any component that
  sends during startup would crash. A tunnel test that claims "no transport"
  must call `transports.SetOnline(false)`.
- A zero-hop outbound path is built and recreated without an inbound tunnel;
  `OutboundPathNeedsInboundTunnel()` is the single predicate for both call
  sites.
- A signature-valid RouterInfo with no usable address is parseable and
  storable for the Java 54-minute grace; tests must assert the address
  contract (`HasValidAddresses`/`IsPublished`/`IsReachableBy`), not
  `IsUnreachable`.
- Cache fixtures use the canonical artifact name (`<shard>/routerInfo-<b64>.dat`,
  `profile-<b64>.txt`, `destinations/<b32>.<type>.dat`); a prefix-less name is
  `Foreign` and must never be loaded or deleted.
- Boost `tribool` is read with `indeterminate()` plus an explicit boolean
  conversion, never with `!=`/`!`.
- HTTP `Connection` option tokens are case-insensitive: websocket upgrade
  detection goes through `HasConnectionUpgradeToken()` in both the tunnel
  parser and `HTTPProxy`, never a byte-exact `pgrade` search. An origin-form
  `Host` without a port is valid and defaults to 80; only CONNECT requires an
  explicit port.
- A tracker response carrying `failure reason` keeps its retry ladder; the
  next request is scheduled only in the success tail of
  `ParseTrackerResponse`.
- `AddressBook::GetAddress()` strips an explicit `.b33` before reading the
  final label; reading it after only `.i2p` yields the literal `b33` and makes
  every explicit b33 name unresolvable.
- An all-zero X25519 scalar is not key material; the load paths fail closed,
  and `CreateECIESX25519AEADRatchetRandomKeys` wipes every non-null output
  buffer on failure, so callers must use scratch buffers.
- IPC direction is a compile-time registry property: a request is received by
  workers only (the Windows pre-dispatch `WorkerHello` is the sole exception),
  a reply by the requesting side, and the typed `Error` is receivable by any
  endpoint. `ValidateDirectionInvariants()` must keep covering the whole table.
- The restart ladder's eight waits total 61.75 s (the eighth is the 30 s cap),
  so it spans more than one stable period. It is a count budget with a
  terminal state, not a rolling window, and a late stability observation must
  not revive a spent budget.
- Tool CLI streams: every section is validated before the first stdout byte;
  `-h` is stdout/0, usage/runtime errors are stderr/non-zero, and an optional
  file section succeeds with a stderr note. `routerinfo` disables the
  transports reserved-range admission for its own inspection process but keeps
  the public-endpoint policy for generated rules.
- Repository-relative path comparisons in Perl/CMake normalise separators (and
  case-fold on Windows) in one helper; Win32 `select()` is sockets-only, so a
  two-pipe child capture merges stderr instead. `.gitattributes` pins LF for
  text so a Windows checkout cannot turn the catalogs into CRLF.
- Man pages belong to their component on every non-Android platform. A
  workflow check against a 0700 service directory needs `sudo`; EACCES is not
  "missing". A GUI-subsystem Windows binary under headless CTest must be
  launched by a bounded driver that reports its exit status and output.

Two tests remain `CI failure` with diagnostics rather than a proven fix:
`test-ssu2-control-plane` (locally produced RouterInfo fails its own re-parse)
and `test-leaseset-encrypted-freshness` (hand-rolled sealed fixture does not
parse), plus the Windows `i2pd-version` launch hang. No compiler, CTest,
Gradle, Doxygen, package or workflow was run for this note; every entry is
Implemented / static until the corrected revision passes a manual dispatch.

## Doxygen partial-parameter guard (2026-10-31, static)

The `41248772071` source-docs job stopped at
`libi2pd/Elligator.h:33` because `Elligator2::Encode` documented `highY` and
`random` but not `key` and `encoded`. Doxygen's `WARN_IF_DOC_ERROR` reports
a function that names *some* parameters and leaves others out, and
`WARN_AS_ERROR` makes it fatal. `WARN_NO_PARAMDOC` is disabled, so a
documented function with no `@param` at all is intentionally accepted: do
not mass-document every parameter, and do not assume a new `///` block is
checked because an older `/** */` header passed.

Both comment forms are in scope, including files under `daemon/`, `tui/`,
`tools/` and `android/app/src/main/cpp`. `tools/scripts/check-doxygen-params.pl`
(`doxygen-static`, also run in the workflow Perl step) mirrors the rule over
the `Doxyfile.source` roots and reports file, line and missing names; it is
a compile-free guard, not a replacement for the manual Doxygen lane. A new
partially documented function must fail that check, and a `@param a/b`
spelling is not a substitute for separate `@param a` and `@param b` entries.
The same guard resolves `@ref`/`\ref` targets against the classes, enums,
namespaces, typedefs, macros and callables collected from the tree; a data
member or ordinary word (`@ref mutex`, `@ref uid`) is not extractable and
belongs in backticks instead. Javadoc inline tags (`{@code ...}`,
`{@link ...}`) are not Doxygen syntax in C/C++ comments: `@code` opens a
block with no matching `@endcode`, so use backticks. `@code`/`@endcode` and
`@verbatim`/`@endverbatim` must balance.

## Sixth CI batch: executed suites and Windows containment (`dc5540ae`, 2026-11-01, static)

Runs 41248772071 (Linux/Android), 41248774956 (Windows), 41248777820
(OpenBSD), 41248780574 (Fuzzing, success), 41248783388 (Packaging, success)
and the documentation rerun 41249881405 on `c1125a75` were read with `gh`.
CE-066/CE-067, RT-007..RT-010 and TF-036..TF-043 record the evidence. The
per-test log echo added in `tests/log-support.cpp` named the cause of both
previously open tests, so keep it: a failed `assert` must keep printing the
product's own diagnostics.

Load-bearing lessons:

- A RouterInfo option is one length-prefixed value. `pq=4,3` is
  `0x03 '4' ',' '3'`; two strings around a raw comma make the RouterInfo
  unparseable. Assert the wire bytes, not only the round trip.
- Capacity (`maxLen - offset`) is the memory-safety bound for a tunnel cell;
  a declared length may reserve `TUNNEL_GATEWAY_HEADER_SIZE`, so it needs its
  own floor. Never reject a pool cell because it declares six bytes less.
- A parser must not mutate live state before the enclosing document
  validates. Tracker `peers` parse into scratch storage and commit only on a
  fully valid, non-failure response.
- SAM version bounds are compared with Java `VersionComparator` semantics:
  the dotted depth is not fixed and `3.0.0...0.1` is `3.0`, not malformed. An
  RFC 7616 response is bound to its `nc`, so tests need one vector per count.
- Windows `PROC_THREAD_ATTRIBUTE_*` values must outlive `CreateProcess`; a
  block local is a dangling pointer that yields `ERROR_INVALID_PARAMETER` for
  every image. AppContainer profile SIDs from userenv are `FreeSid`-owned.
  A nested Job Object cannot carry UI limits: keep
  `KILL_ON_JOB_CLOSE`/resource limits, drop only the UI restrictions, and
  report the reduction; retry once without `JOB_LIST` only for a rejected job
  attribute, assigning the suspended child before it runs.
- A GUI-subsystem Windows image answers `--version`/`--help` at the first
  `WinMain` instruction from the raw `GetCommandLineW()` line, before any
  argv or daemon state, writing only to inherited handles (never
  `AttachConsole`) and using no CRT `__argc/__argv` fallback. An empty
  captured answer is an observability limit; the exit status and termination
  remain mandatory.
- `i2pbase64` decodes per quartet so padding terminates the stream;
  `data after padding` is a distinct diagnostic across read boundaries. CLI
  tests never grep an `argv[0]`-bearing usage line.
- Doxygen merges declaration and definition documentation: `@param` belongs on
  the declaration only. The static `doxygen-static` checker also rejects
  in-block repeats and header/definition duplicates.

## Linux OpenSSL branch workflows (2026-11-01, static)

Linux builds are two `workflow_dispatch` workflows:
`build-linux-openssl3.yml` and `build-linux-openssl4.yml`. Each runs a
GCC/Clang matrix against the latest Homebrew `openssl@3`/`openssl@4` bottle
and reuses `.github/actions/linux-openssl-build` for the build, full CTest,
focused subset, label inventory, Perl checks and artifact upload. The shared
action verifies that the installed keg's version equals the formula version
and that its major is the claimed branch before configuring; the bottle is
selected by `.github/actions/brew-toolchain`'s `openssl` input. Do not add a
source-built OpenSSL download back to any workflow: `check-workflows.pl`
requires both branch workflows, their formula selection, and rejects
`openssl.org/source`/`OPENSSL_SHA256`/`OPENSSL_PIN`. The manual lanes are
split by concern: `build-linux.yml` owns the component-install and interop
jobs, `build-android.yml` owns the arm64 and opt-in API 29 UI jobs, and
`validation.yml` owns C++ documentation, the compile-free agent checks,
opt-in Perl quality, the sanitizer matrix and the bounded fuzzing smoke.
Do not recreate an aggregate `build.yml` or `fuzz.yml`: `check-workflows.pl`
requires each job to stay in its owning workflow.

## Seventh CI batch: spans, containment and Windows diagnostics (`4e776a39`, 2026-11-01, static)

Runs 41320539612 (Linux/Android), 41320545934 (OpenBSD), 41320542948
(Windows), 41320548839 (Fuzzing, success) and 41320551977 (Packaging,
success) were read with `gh`. CE-069, RT-011/RT-012 and TF-034/TF-043..TF-047
record the evidence.

Load-bearing lessons:

- `std::span<const uint8_t>` converts only from `uint8_t` ranges. A
  `std::string` payload needs one borrowing helper with
  `reinterpret_cast` and full-expression lifetime; it blocked every Linux,
  OpenBSD and sanitizer target.
- A Windows fixture basename whose stem is `NUL`, `CON`, `AUX`, `PRN`,
  `COM1-9` or `LPT1-9` is the device in every directory and with any
  extension. Use a compound stem and pin the written bytes; a tool that reads
  EOF and exits 0 is not evidence of a lost-output defect.
- A supervisor test must start its worker through the production
  `RunWindowsWorker`; a hand-rolled Ping loop skips the `WorkerHello` and role
  binding that `AcceptBound` requires and silently turns a real spawn test
  into a skip.
- `CreateProcessW` may modify its command-line buffer, so every retry builds a
  fresh copy. Containment is unconditional: refuse `useJobObject=false` or an
  invalid job handle instead of spawning an uncontained worker, and drop the
  listener/pipe name with the released generation.
- The Windows `--version` hang survived the `GetCommandLineW` rewrite: with
  empty output the block is before the handler. Answer from the raw command
  line at the first `WinMain` instruction, never attach to a console, never
  fall back to CRT `__argc/__argv`, and keep loader/import diagnostics in the
  Windows workflow. A GUI image may make the banner unobservable; the driver
  requires it only when captured and still fails a real hang.
- MSVC `0xc0000374`/SEGFAULT in unchanged TUI or privsep tests with clean
  audited ownership chains is a process-wide memory fault until a PageHeap or
  minidump shows otherwise; do not invent a fix.

## Preventive subsystem audit (2026-11-01, static)

This increment did not wait for a new CI failure: it reviewed the areas that
the previous batches touched and the ones their fixes could have left unsafe.
No compiler, CTest, sanitizer, Gradle, device, package or workflow was run;
every correction is Implemented / static, Pending CI compilation and Pending CI
tests. The evidence is RT-013..RT-021 and the new regression list.

Load-bearing invariants:

- A receive loop keeps one fixed-capacity record buffer for the whole call. A
  tolerated refusal that continues the loop must decode a `string_view` of the
  record, never `resize` the storage; otherwise the next record is truncated
  by the kernel and reported as a fatal ancillary-data fault. A typed `Error`
  may only name a type that has a registry row, in both the POSIX and Windows
  channels, or the peer cannot decode its own refusal.
- A frame type is derived from the capability actually attached, not from the
  call site. `ConfigureLogFd` is `RequiredFile`; a syslog or foreground sink
  has no descriptor and must use `ConfigureLog`. The stale-reply drain before
  a supervisor reply is bounded, and `Cancel` remains advisory.
- A `Stop()` that runs on its own event-loop thread keeps the thread object
  and lets the owner join it. Detaching is a lifetime defect, not a shutdown
  strategy. A failed configured service must fail the start; on POSIX
  `ThrowFatal` has no throw function, and on Android the lifecycle helper owns
  exactly one rollback stop.
- A deferred handler on an io_context that survives `Stop()`/`Start()` holds a
  weak lifetime token plus the run generation (if any), checks the stopped
  state and never dereferences a replaced `unique_ptr`. Publish every
  handler-visible member before creating the thread. `Transports` is the only
  object with such a surviving context; do not copy the pattern to
  `SSU2Server`/`NTCP2Server`, which are destroyed with the context.
- A stateful provider cipher context is never shared between threads or
  sessions. One `GarlicDestination` serves every ratchet session from several
  threads, so the AEAD wrappers stay stateless and use a thread-local context
  that every call re-initializes. Secret tag files are replaced by one private
  atomic write, not chmod-then-reopen.
- Untrusted parser fields are staged and committed only after the whole
  document validates, even when the document also carries a failure reason.
  Win32 device names are recognised with their trailing-space/dot spellings
  and rejected as payload components. The reserved-device fixture trap applies
  to tests too.
- Clearnet reachability has one predicate. IPv4-embedded IPv6 spellings must
  be decoded to their IPv4 bytes before the private/loopback table is applied;
  a per-proxy copy of the table is how the bypass reappeared. A protocol error
  reply never echoes a client-supplied parameter into a quoted field.
- `Put(text, limit)` is a terminal-column budget. UTF-8 policy lives in
  `tui/TerminalText.h` and is shared by the Windows backend, the layout
  arithmetic and the portable regression; never add a second width table. The
  decoder rejects overlong forms, surrogates and values above U+10FFFF as one
  U+FFFD unit.
- A broadcast never persists a router run. `BOOT_COMPLETED` may only request a
  restore of a persisted non-stopped intent (plus the autostart marker), so it
  cannot overwrite an operator stop or revive an expired drain. SAF grant
  status is read on the service's `safWorker`, never on the main thread, and
  every picker result carries a generation plus `isAdded()`.
- Deployment definitions are one contract: the service checker derives the
  daemon option allowlist from `libi2pd/Config.cpp`, the 660 s stop budget must
  match across managers, OpenRC/runit log paths use `0700`/`0600`, and every
  OpenBSD `@sample` has its `share/examples` mirror. `services-static` and
  `packaging-static` enforce these without a package build.
- A fixed test path scanner must anchor each registration on its own
  `set_tests_properties` call, accept `RUN_SERIAL` as well as the shared
  resource lock, and recognise the two-statement `temp_directory_path()`
  form. `string(FIND)` has no start offset: search the remaining suffix and
  convert the relative match back to an absolute position.

Open items reported by this audit and tracked in TODO: SSU2 send/receive
socket sharing and the missing established-session cap (`NET-172`), the
undeadlined 2-byte NTCP2 length read, `ThrowFatal` on the SSU2 receive-error
path, the OpenBSD pledge-file line bound, the netDb throttle eviction, the
removal of unused unsafe session accessors, the RPM in-source `%cmake`
question, and the OpenRC default stop signal.

### Preventive audit continuation: record signing and session ownership

- A record's signature length is the identity's, never the signer's. An
  offline/transient `PrivateKeys` signer of a different type writes past a
  buffer sized by `GetSignatureLen()`; refuse it for RouterInfo and LS1
  instead of publishing an unverifiable record. A cache artifact name is
  bound to the parsed identity hash before any write.
- A decrypted LeaseSet2 overwrites `m_StoreType` with its inner type. Keep an
  immutable outer-layer marker for layout and freshness decisions, and never
  read `GetBuffer()`/`GetStoreType()` without `IsValid()`.
- A control line that matches no known command is never logged verbatim: a
  tab-separated or mistyped `SESSION CREATE` can carry `DESTINATION=` private
  keys or `PASSWORD=`. Log the length and field count instead. Session
  identifiers echoed in a quoted SAM field pass the same name rule as
  `SESSION CREATE`.
- A `shared_ptr` member read from more than one thread is guarded by a leaf
  mutex and copied per use; `if (m_X)` is not synchronization. A stale
  resolver/completion carries an identity check and cannot clear a newer
  registration.
- A fail-open configuration migration is a defect: a legacy `accesslist`
  whose entries all fail to parse denies every peer. Only an absent value
  means "no whitelist".
- A terminal protocol frame is written before the socket closes; the flush is
  bounded by the reply deadline, and every dropped/oversized/queue-full path
  still terminates.

## Eighth CI batch: record hashing, script policy and branch verification (`4f76f65f`, 2026-11-02, static)

Runs 41359789894/41359792345 (Linux OpenSSL 3.x/4.x), 41359794983
(Linux and Android), 41359799518 (OpenBSD), 41359802036 (Fuzzing),
41359804259 (Packaging) and 41359797195 (Windows) were read on `4f76f65f`.
CE-070, CE-071, CI-003 and CW-010 carry the evidence.

- `Tag`/`IdentHash` expose only a const `data()`; the non-const conversion
  is on the object. An OpenSSL `SHA*` call writes through its third
  argument, so pass a mutable array (or the object), never `.data()`.
- A CMake script run with `cmake -P` has no `cmake_minimum_required()`.
  CMP0012 OLD makes `while(TRUE)`/`if(TRUE)` see an undefined variable,
  silently skipping the body, and re-reads a TRUE-valued variable as an
  undefined name; use `while(1)`/`if(1)` and declare
  `cmake_policy(SET CMP0012 NEW)` before branching on a boolean variable. A
  packaging-only CMake 3.x can therefore fail or silently weaken a checker
  that passes under a newer local CMake.
- A composite action does not inherit another action's `brew shellenv`,
  virtualenv or exported PATH. Resolve the tool by absolute path with a
  PATH fallback, and never suppress the lookup error into a misleading
  "package missing" diagnostic.
- A platform guard that compiles out the only use of a shared parameter
  produces an unused-parameter warning on that platform. Mark it
  `[[maybe_unused]]` with the reason; do not change the signature or add a
  suppression flag.
- A job stopped by the first compile error says nothing about later targets
  in that job. Do not upgrade Android, OpenBSD, Windows, sanitizer, fuzzer or
  packaging status until a run compiles past the reported point.

Manual CI is now split by concern (`build-linux.yml`, `build-android.yml`,
`validation.yml`, the two OpenSSL branch workflows, Windows, OpenBSD,
packaging); each job must stay in its owning workflow.

### Platform audit continuation (`4f76f65f`, 2026-11-02, static)

The completed Windows run (`41359797195`) reports only CE-070 in both MSYS2
and MSVC; no second Windows diagnostic exists, but every target after
`libi2pd` is still uncompiled. The OpenBSD lane configured with LibreSSL
4.4.0 and compiled the privsep objects with zero warnings before CE-070.

- A platform test reads `SupervisorStatus::Get()` (or any `std::optional`)
  through a checked accessor; `->` on an empty optional is undefined
  behaviour and stays green in the `/UNDEBUG` test build.
- An unveil/policy root of `/`, `//` or `///` is refused by both the policy
  builder and the applier. `IsKnownPledgePromiseName()` is the single promise
  authority; an unknown token must fail before `pledge(2)` aborts a worker.
- The OpenBSD `imsg_free` descriptor ownership and the `recvfd`-with-offered
  control-buffer interaction are unproven until a live run. Do not "fix" them
  from memory.
- A security guard added below an early `return` is dead code and its
  regression fails: the NAT64 branch in `IsBlockedClearnetTarget` had to move
  above the zero-prefix return. Every new classifier branch needs a positive
  control that reaches it.
- The MSVC lane must build and select every Windows-only test it claims;
  `test-win32-shutdown-deadline` was missing from both lists.

### Continuation review seams

Charge asynchronous resource reservations before publishing work to another
executor. Logical cancellation does not release a reservation while the
physical work can still run; otherwise cancel/retry floods bypass the bound.
Use the owning subsystem's ledger and generation authority rather than a
second uncoordinated request counter.

Executor and IPC authority require separate review: an empty executor needs
admitted work or a per-run guard before launch, while a single-flight worker
reply needs operation, request, generation and artifact correlation. A stopped
queue is not drained, and a local Busy result is not proof of channel health.
Keep the focused executor and storage source contracts in the manual
control-security lane when those implementations move.

When triaging SHA-512 fixtures, inspect the output buffer's full algorithm
size and the downstream reader's required length before attributing a stack
report to an adjacent object. The crypto skill records the EdDSA reference
helper's fixed-size result contract. For the optional torrent RPC, review
session publication against the Stop admission barrier and the cancellation
drain before restart; an executor timer cannot enforce a wall-clock bound
while that executor waits synchronously on engine work. See the torrent
skill and `docs/torrent/security.md` for the current boundary.

## Transport fail-closed and torrent availability continuation (2026-11-04, static)

- An AEAD return value is a transmission gate: SSU2 PeerTest, HolePunch,
  TokenRequest and Retry must not increment the payload length, send, or
  charge sent bytes after a failed encryption. Pass the real fixed-buffer
  capacity to the helper, not a length derived from attacker-controlled data.
- Bound the frame before sizing a stack buffer from it. `ProcessNextPacket`
  and the proxy path reject frames above `SSU2_MAX_PACKET_SIZE`; the UDP
  receive buffer size is not the parser contract.
- X25519 is a mandatory provider capability for NTCP2, SSU2 and the ratchet.
  Probe it with a real key-generation round trip and fail startup when absent.
  A capability field that no caller reads is a false claim: remove it or wire
  it to a real decision.
- Ed25519/RedDSA encoders are part of the success flag. A point or scalar that
  cannot be encoded must zero the complete signature or blinded output, never
  return a partial value with success.
- Routine torrent resume persistence is throttled; stop, removal, completion
  and final shutdown always save immediately. Promotion of a missing payload
  is a filesystem error and must invalidate covering pieces on the service
  thread, never mark the file complete. Swarm availability is a clamped union
  of established peer bitfields and is never a local completion claim.
- TUI torrent actions use the exact wire-token classifier from
  `TorrentStatusToken`, never substring matching. Unknown tokens send no
  command.
- A stopped datagram session releases its queued messages; a retained handle
  may queue again but must not keep shutdown payloads alive.
- Tool crypto guards are detected by declaration identifier, not a fixed
  variable name. `verifyhost` keeps the positive verdict on stdout and every
  rejection on stderr.
- Android main/instrumentation sources stay on the API-29 floor: the Java 25
  denylist includes inherited `SequencedCollection` methods, `String.stripIndent`,
  `Math.clamp` and `Thread.threadId`. Metric labels associate their value view
  with `android:labelFor`.
- The latest upstream review window is `988ef86e..fbae70ef`; its per-commit
  dispositions are in `docs/upstream-sync.md`. Do not port the intrusive
  receive queue or connection replacement without fixing pooled ownership and
  identity-keyed removal first.

## Registration and loader evidence continuation (2026-11-20, static)

Trace stream admission through both indexes and every factory consumer. A
reused numeric key does not authorize removal of a successor; compare the
registered owner. Roll back partial index insertion while a caller retains
the object, and commit backlog handoff before invoking external callbacks.
Typed refusal must complete asynchronous callers without swallowing their
callback exceptions. Keep general allocation/provider failure completion
and stopped-executor affinity as separate review tasks.

For loader initialization failures, an executed debugger arming marker plus
LdrpInitializationFailure identifies aftermath, not the failing DLL. Enable
per-image loader snaps before the authority-free probe, restore exact prior
registry type/value/absence, and keep one absolute collection deadline.
Never trace credential-bearing worker command lines to obtain this evidence.

## Enclosing dispatch and source-contract review (2026-11-20, static)

Factory rollback does not cover later caller allocations or synchronous
executor dispatch. Trace each published reservation until handoff returns,
retire by exact run/key/live-owner authority on exception, and keep accepted
asynchronous expiry separate. Never invoke user completion during unwind.
A named callable refactor must update source extractors and negative mutation
operands together; mutation witnesses must remain explicit. A source-check
failure is neither a compiler failure nor a sanitizer report.

## Per-operation source authority and diagnostic exit (2026-11-20)

After a witnessed source mutation, verify that another consumer cannot
satisfy the same generic needle. Review each receiver and operand plus
unknown/duplicate operations; global replacement is not an independent
negative control. A process-exit debugger notification must not request a
resume after the final process exits. Retain original worker status and
module provenance separately from collector errors.

## Readiness and tracker timer exception boundaries (2026-11-20)

Timer ownership publication follows successful wait registration. Queue
selection must secure storage before moving callbacks; rearm failure must
complete both selected and still-pending consumers outside locks, preserving
selected outcomes and stop precedence. Trace tracker registry admission
through timer setup and outer HTTP/callback construction, with exact
non-reused authority rollback and no replay or callback during unwind.
A green sanitizer suite without these injected faults does not validate
these exception paths. Recheck source extractors after changing order.


For deadline fault fixtures, check the finite expiry against the same
clock input used by production selection and against the disabled-deadline
sentinel. A rearm-failure test must witness which callbacks were selected
before asserting that the remaining callbacks received a failure.

Android release signing is opt-in on main. The approved release environment
belongs only to the isolated signer. Keep checkout, Gradle and repository
code in the secret-free build job. Maintain the application ID
`dev.uhden.i2pd` separately from the Java and JNI namespace.

For Android signing, pin literal package separators independently in the
unsigned and signed APK checks. For the closed Windows startup diagnostic,
check observed child results after arming and exception evidence but before
classifying a nonzero debugger exit. Keep both failure paths fatal.

A bounded Android emulator startup does not bound failure-time ADB reads.
Keep independent diagnostic deadlines and upload the host log even when
no device connects. A failed documentation tool installation must not
produce a misleading secondary source-scan failure.

Before launching an Android virtual device in CI, verify that the producer
and emulator share the same AVD lookup directory. Require the expected
configuration files and exact emulator listing before waiting on ADB.

Android UI preflight must check KVM as the emulator's runner user before
the native build, retain the acceleration report, and keep device access
limited to the ephemeral job runner.

For an Android JNI ABI comparison, treat the Java declarations, checked-in
header, native definitions and emitted javac header as separate evidence.
Source comparison belongs in static CI; executing CheckJNI requires the
device lane and its result cannot be inferred from header agreement.

An atomic tracker batch must stage tracker data and slot metadata together
under the registry lock. Preserve stable slot IDs on rejection and keep a
positive admission control after the capacity regression.

Keep distribution toolchain evidence tied to explicit compiler and
provider selection as well as the resolved package versions. Record the
provider series covered separately from the exact version floor.

A Clang compatibility claim must identify the C++ standard library.
Distribution CI selects the GCC 13 install directory for Clang 17 and
records the package versions. libc++ coverage requires its own evidence.

Review JNI initializer calls that write through another member against
the member declaration order. Add input controls that allocate storage
and exercise both exact input caps and rejected input. Bound device
instrumentation separately from the enclosing job so evidence can upload.

For Perl parser and inventory fixes, bind captures to lexical match results
before consuming them across guards, and use definedness when the grammar
allows empty or zero values. Distinguish passing Test::More results from a
later Perl::Critic exit. For interoperability, record when a pinned reference
and vectors pass but a differential binary was not supplied.

When a source checker changes a closed configuration literal, search every
synthetic producer for the setting and its old spelling. Verify positive
fixture baselines before mutating an independent field. Obtain evidence for
each prerequisite independently when one cross-platform fixture blocks
later diagnostic phases.

For Binder recovery, a thrown RemoteException does not confirm process
death. Keep writer authority fenced until a matching death notification
or a negative liveness check. Verify artifact types in packaging audits
before inferring debug symbol completeness from successful main packages.

For LeaseSet cache expiry, select and remove the same entry under the
cache lock and release the retained owner outside it. Keep validated
refresh publication in DatabaseStore processing so a deferred
completion cannot overwrite or reparse a published snapshot.

When a caller's deadline and thread interruption both abandon a SAF
operation, check that both preserve typed results and request cancellation
under the same operation authority. Keep actual provider behavior separate
from static cancellation-path evidence. A diagnostic mutation must witness
its edit even when its expected outcome is acceptance.

A queued LeaseSet timer or drop completion needs both current request
identity and current send attempt. Removing the lookup key alone does
not invalidate an already queued callback on a reused key.

## Direct UDP delegation

`privsep.network` selects the Linux SSU2 datagram worker only. Require
authenticated generation and request identifiers, exact family and length
bounds, and a complete batch before any send. Only a successful bind and
post-bind seccomp seal permit acknowledgement. No descriptor handoff,
proxy bypass, replay on reply loss or local socket fallback is allowed.
NTCP2, non-Linux platforms and auxiliary networking remain separate work.
Do not infer removal of core network authority from this mode.

## Windows manual distribution

Keep the roff pages under `man/` canonical. Windows release ZIPs and the
installer consume the verified `openi2pd.chm` from the standalone
`windows-manual` target. The generated topic files, stylesheet, contents and
index stay in the build directory. The Windows documentation job is manual.
Review aliases, section metadata, offline references and packaging consumers
when adding a page. Generated HTML Help does not add a browser console or a
runtime web asset.
Keep the negative roff fixture in a PowerShell array. The existing crash
command checker reserves the first here-string for debugger commands.

For Binder retirement failures, compare the failing generation and process
against adjacent tests before changing a deadline. A later success on the
same process separates an earlier retirement admission or delivery failure
from slow Binder death notification. Trace other same-process publishers
of control endpoints during a rebind.

When changing diagnostic regex formatting, inspect every textual source
guard that consumes the fixture. Store the expected diagnostic in a
literal operand and interpolate it as quoted text. For a last-unbind
test, own a Binder death registration independently of the service
connection and release it after observing the exact broker generation.

When a closed startup comparison isolates a launch flag, retain the
job, token and handle policies in the production fix. Verify the full
worker handshake and shutdown independently of the probe exit.

Check every independently configured build tree when auditing strict
compiler options. A wrapper may configure a second cache even within
the same successful job. Retain the secondary transcript and verify
that removing its flag alone fails the source contract.

## GitHub security integration (2026-12-19, static)

The repository keeps all repository-owned GitHub Actions workflows manual-only
(`workflow_dispatch`, with `workflow_call` restricted to dedicated reusable
workflows invoked by manual dispatch), including manual `security.yml`
dependency review.
GitHub-managed services are distinct from workflow files: `dependabot.yml`
configures version updates only, while alerts, security updates, secret
scanning, push protection, private vulnerability reporting, CodeQL default
setup, repository rulesets and environment protection are administrator-visible
settings. Do not assume a local file enables a remote feature; verify with
read-only `gh api` calls and report admin-only changes as pending. Never add
automatic `push`, `pull_request` or `schedule` triggers for dependency review
or CodeQL. CodeQL default setup is currently configured remotely and is
mutually incompatible with an advanced CodeQL workflow; do not add one until
an administrator deliberately switches setup types.

Security policy lives in `.github/SECURITY.md`; GitHub Private Vulnerability
Reporting is the preferred channel and public issues must not carry
vulnerability details. Do not invent email addresses, deadlines, bounties,
maintained versions or SLA commitments. Maintainer advisory/CVE handling and
secret handling are documented in `docs/security/vulnerability-management.md`;
remote settings and coverage are documented in `docs/security/github-security.md`.
The manual Security workflow also exports an SPDX SBOM through the
asynchronous dependency-graph generate/fetch-report API; do not depend on the
deprecated synchronous SBOM endpoint. Actions SHA pinning is required in the
repository configuration, and the active main ruleset blocks branch deletion
and non-fast-forward updates while allowing normal fast-forward pushes.
Keep `.github/ISSUE_TEMPLATE/config.yml`, README/CONTRIBUTING entry points and
the docs navigation coherent. Dependabot covers only present supported
ecosystems (`github-actions`, `gradle`, `docker`, `vcpkg`); no artificial C++
manifest is created, and the vcpkg baseline, `VCPKG_COMMIT` env pin and both
Android checkout steps must be updated together. Dependabot PRs receive no
automatic CI and require manual dispatch on the published revision.
Keep both the workflow root and the composite action glob in the Actions
directory list. Check upstream pins inside each action when reviewing updates.

Use only public certificate output in `famtool` examples. Keep generated
private key files out of transcripts and documentation.
Local secret hygiene uses `.gitignore`/`.dockerignore` patterns for keys,
keystores, backups and environment files; preserve tracked public `.crt`
trust anchors. Never log, commit or request real secrets in reports, fixtures
or CI artifacts. `tests/check-security-integration.cmake` (manual static lane)
pins policy, reporting, Dependabot, workflow and ignore contracts. Keep the
CI and documentation skills synchronized; track remote validation as pending,
not validated, until the published revision is manually checked.

When comparing signed import outcomes across platforms, record the
verified content extent separately from the outer file length. Exercise
an accepted signer before checking archive rejection. Never let a
negative test pass only because an earlier case retired the signer.

## Native parity integration

The approved register in docs/FEATURE-PARITY.md supersedes historical
backlog descriptions. Check the per-ID implementation and outstanding
columns in PROGRESS.md before claiming parity. A loaded trust summary
is a point-in-time observation. Never reuse its validity flags for
authorization. Android policy writes cross a same-UID process boundary.
Verify the scheduled revision separately from the active snapshot.
IPC version 6 added Windows file delegation, version 7 added Unix
fixed-router-file reads, and the current protocol version is 8, adding
Sybil report listing (types 48/49) and the 96-byte private-input selector
ceiling with v6/v7 bounds retained. Review the MessageSpec registry before
using historical v5/v6/v7 role or payload assumptions.

## Native parity acceptance boundaries

Trace optional operations from their actual owner to the final result.
An authorized restart exit is not proof of successor readiness. A
signed SU3 worker response still needs complete batch validation by the
core. A listed LeaseSet credential is neither a fresh daily store key
nor evidence of successful decryption. Keep these distinctions when
recording platform-specific evidence in the parity register.

## Parity follow-up evidence

The December 21 follow-up register reuses earlier proposal IDs for
additional scope. Match evidence to both the ID and the behavior under
review. A successful baseline test does not exercise a new fault path.

For a parity register with reused IDs, match the approval section and
baseline before updating progress. Tie each result to the commit tested.
Check full I2NP header consumers by reader type. Reconstructed transport
headers and opaque forwarding do not have the same checksum contract
as local conversion of an opaque message.

For a supervised restart, check the successor's published generation
after PID lock transfer and service startup. A starting successor
must withhold its generation and cannot accept restart requests.
Test stop during startup before interpreting the TUI result.

For a transport policy comparison, identify the clock units and both
events being timed. Compare required and optional token consumers
separately. For admission counters, distinguish reservations from
established sessions and queued reloads from installed revisions.

## Private name resolution and reviewed changes

Keep operator tunnel lookup separate from proxy, SAM, I2CP, feed and
public export consumers. An unavailable private index must not silently
select a public record. Test both directions of shadowing and invalidate
reviewed operations when either the private or public revision changes.

## Cross-platform parity diagnostics

For anonymous torrent scratch, check platform guards on descriptor
ownership as well as opening. Keep worker handles independent. For
peer tests, distinguish a recent completed exchange from an attempted
probe and from gateway mapping observations shared across protocols.

For a mixed native UI change, check the exact staged parser, owning
daemon branch and Android operation validator together. Keep the
destination pool preview and apply paths separate. A page offset counts
rows that have a pool, and a displayed ordinal never authorizes a write.
The volatile default for torrent history applies at metadata admission,
not when a pending magnet first appears.

## Offline policy and private artifact reviews

A regional exclusion table is separate from the reloadable operator
blocklist. Inspect startup digest verification, both endpoint checks and
the multi-address netDb filter. Never authorize a network query to fill
a gap in operator-provided data. Check overlapping networks even for
codes outside the selected set.

For storage extensions, review the direct fixture switch and worker
registries together. A missing delegated RouterInfo must remain absent
until reconstruction. The default RouterInfo constructor is protected.
Do not infer liveness from an unclaimed OpenBSD storage slot or a
successful write to an IPC channel.

## Delegated persistence and delivery evidence

For PROP-417, check the supervisor forwarding path as well as the
worker before claiming delivery. Use the same slot and exhaustion
fixtures on promotion. For PROP-504, review reader-only, remover-only,
absent and failed writer states. An installed reader does not authorize
a direct write. Preprovision the control TLS pair for delegated
artifacts, including mismatch recovery. Check staged insertion context
after splitting adjacent configuration and platform guard changes.

## Native audit and release preparation continuation (2026-12-21, static)

The read-only Java 2.14.1 audit approved PROP-1201..PROP-1220; their
implemented-static inventory, prepared tests and deferred candidates are
in `docs/FEATURE-PARITY.md` and `PROGRESS.md`. Address-book signed
Proposal 112 entries now verify canonical preimages and stage actions in
the explicit local review queue; origin matching alone is never
authenticity. The product version centralizes in `libi2pd/version.h`; at
this historical audit the I2P wire version was 0.9.70 (the later December
24 parity continuation advances it to 0.9.71 to match Java 2.14.1's
published API version) and the network ID remains 2. Release tags,
artifact provenance, checksum and publication rules live in
`openi2pd-release`; each stable release exists only as an immutable tag on
the validated main commit. Static implementation is not dynamic validation:
record exact manual CI runs and keep unresolved platform, interoperability
and isolation limits explicit in the readiness register.

## Manual CI regression follow-up (2026-12-22, static)

The manual runs on `826f9b268` stopped on four static roots:
`LeaseSet2` accessed the private base lease container and `NetDb`
needed a base `LeaseSet::IsPublic()` virtual; `SAM` copied the owner
`io_context`; `tools/CMakeLists.txt` used `${CMAKE_CURRENT_SOURCE_DIR}`
for the repository-root `tests/i18n-catalog-fixtures.t`; and
maintenance/workflow fixtures lost escaped spaces, matched only a path
prefix, and failed to restore a shared temporary workflow. The fixes
are Implemented / static only. Fresh manual CI is required before
claiming compilation, static-lane, packaging, sanitizer, fuzzer,
Android, OpenBSD or Windows validation for this correction. The
completed MSVC job also exposed `Reseed.cpp`'s free
`boost::asio::async_read_some`, a const `identityLen` reassignment in
`RouterInfo.cpp`, and private address helpers needed by
`LocalRouterInfo`; those are corrected statically as well. Android
static review also corrected the JUnit report guard to combine
per-class XML reports and the `DisplayTextTest` sanitizer expectation.

## Client handoff and CI evidence

Review teardown through the concrete type used by each rejected or
failed handoff. A public virtual base method can have a protected
override. Check calls after successful registration too, including
exception paths. Verify that repeated retirement leaves a sibling
registered. Compare successful jobs by configuration when a workflow
can skip compilation or run only a signing step.

## Admission after failure or replacement

For queue and storage changes, review the first fallible operation
before publication and the last use of the admission identity. Exercise
failed scheduling, repeat delivery, replacement during an active read
and success on a fresh identity. Distinguish cancellation of pending
work from a rollback of completed effects.

## Cross-platform regression evidence

Keep [the build regression index](docs/BUILD-REGRESSIONS.md) connected
to the detailed CI histories. Distinguish the first failed target from
independent targets built later by Ninja. A retained executable and its
checksum establish build provenance only. Check run and job results
before recording test execution.

When moving Android sources, verify all Java and AIDL source sets, the
standalone probe, JNI names and class lookup strings, generated headers,
fixture producers, XML views and test report selectors. Preserve the
installation ID and stable Intent actions and extras separately.

## December 22 manual CI follow-up on `4984bc2bf` (static)

Newly reached translation units expose fixture-only compile failures
that earlier stops hid. Qualify namespace symbols at every test call
site, split C++ hex escapes from following identifier letters, assert
nonemptiness before `.back()` when GCC's optimizer can prove an empty
path, and never use Windows legacy macro names (`near`, `far`) as local
identifiers. MinGW headers may omit newer enum members; use values
present on every supported SDK. MSVC `/WX` treats C4456 shadowing as an
error, so rename inner parser locals rather than suppressing it.

Workflow source checkers that parse shell lists must join
backslash-newline continuations before extracting operands, must reject
numeric or embedded redirections as JUnit paths, and must require
`set -euo pipefail` in evidence steps. Never add an empty component to
`LD_LIBRARY_PATH`; resolve tool paths rather than testing an always
nonempty string.

For single-flight IPC request sequences, only the first live
cancellation is retained and stale/replayed IDs consume the same
violation budget in every worker. Authorized flat DHT metadata uses the
same authority predicate for open, replace and remove. Capture
descriptor presence before closing and resetting a received descriptor
instead of re-reading a stale integer. The combined OpenSSL link probe
must reference every capability the selected branch links, the
installed CMake package config must follow whether `Boost::Container`
was actually used by the producer, and helper test executables keep
assertions enabled. The static RPM must install the bundled third-party
notice inventory (`contrib/static/BUNDLED-NOTICES`).

## openi2pd 4.1.0 release candidate (2026-12-22, static)

openi2pd 4.1.0 is the next stable candidate after the published 4.0.0
release. The product triple in `libi2pd/version.h` is 4.1.0; at the
historical candidate the I2P wire version was 0.9.70 (the later December 24
parity continuation advances the worktree to 0.9.71 to match Java 2.14.1's
published API version without moving any release tag), network ID remains 2,
IPC at that historical candidate was protocol 6 (the current worktree uses
protocol 7), and configuration, persisted formats, ABI and service
identities stay compatible. Android keeps applicationId `dev.uhden.i2pd` and namespace
`dev.uhden.i2pd.router`, with versionName 4.1.0 and base versionCode
4010000 plus ABI offsets: arm64-v8a signed 4010003, x86_64 4010004 and
universal 4010005, all above the 4.0.0 codes while retaining the existing
production signing certificate. Debian/RPM/OpenBSD port metadata, manual
pages and `i2pdctl` follow the same version.

All post-4.0.0 changes remain Implemented / static, Pending CI compilation
and Pending CI tests until the complete manual matrix passes on the exact
candidate commit. The immutable `v4.0.0` tag, commit and release assets are
historical and must not be moved or replaced. Create the annotated signed
`v4.1.0` tag and publish assets only from successful runs on that exact
tagged SHA; update the readiness register, security policies, tracking and
release skill after publication with the real run evidence, artifact
digests and confirmed scope limits.

## Release-candidate static audit and test corrections (2026-12-22, static)

The pre-candidate audit and the first executed Linux/Windows test batches on
`1d94c23dc` closed additional release blockers without claiming CI validation:

- RouterInfo copy-on-write introducer mutators must release the cloned
  `SSUExt::mutex` before `InstallAddresses()`; reachability recomputation
  re-enters the same mutex and otherwise self-deadlocks. `SSUExt` copies lock
  around `mtu` and `introducers`, and callers must externally serialize
  `m_Properties` with `CreateBuffer()`/`WriteToStream()`. The legacy ratchet
  `GetRemoteStaticKey()`/`GetRemoteStaticKeyType()` getters are individually
  locked, not one atomic pair; use `GetRemoteStaticKeyIdentity()` wherever
  type and key are checked together.
- The Linux stream-worker seccomp profile permits descriptor metadata
  (`fstat`/`newfstatat`) solely because `Channel::ValidateRegistryDescriptor()`
  checks anonymous socketpair metadata before `StreamSession` handoff; the
  datagram profile carries no descriptors and keeps them denied. Failed
  out-of-session PeerTest/HolePunch sends return false and never arm resends.
- Installed `i2pdConfig.cmake` must enforce the producer's OpenSSL/LibreSSL
  backend and version floor by reading the selected `opensslv.h`; linked
  OpenSSL probes use imported `OpenSSL::SSL`/`OpenSSL::Crypto` targets so
  transitive dependencies survive, while compile-only probes remain raw.
  `WindowsManual.cmake` maintains an explicit man-page inventory (all
  `build/cmake/*.cmake` modules are checked for configure-time globs), and
  appended static Debian copyright fragments must be valid DEP-5 stanzas.
  Android workflow checks include the universal release APK version code
  (base plus highest ABI offset plus one) without publishing that APK.
- Tooling/docs contracts: `famtool` requires `-n family` in every mode
  including `-V`; the TUI man page, TUI/IPC limits, tool inventories and
  release/candidate status wording must match the implementation. Aggregate
  `SHA256SUMS`/`SHA512SUMS` are assembled during release publication from
  exact downloaded validated artifacts; workflows emit per-bundle SHA-256
  files only.
- The pre-candidate Linux/Windows failures were fixture/contract mismatches
  (SAM 8–90 s deadline clamp and parameter separators, LeaseSet2 withdrawal
  rejection, raw 16-peer DSRM cap, async socket-close race, EOF-poll check,
  PeerTest shared ownership) plus the two production defects above. Record
  exact runs, fixes and remaining pending validation in
  `docs/ci/TEST-FAILURES.md`; do not treat old-revision results as candidate
  evidence.

## openi2pd 4.1.0 publication (2026-12-23, validated by CI)

openi2pd 4.1.0 was published as the latest stable GitHub Release from the
immutable signed annotated tag `v4.1.0` (tag object
`a477466f95ee11db67db3d26ebfbd8bfc53562a1`), pointing to validated `main`
commit `ebc9f39c1506e5052de67c0719190cdfd6dcc0fa`. Release URL:
<https://github.com/daviduhden/openi2pd/releases/tag/v4.1.0>. The release
has 24 assets, including verified aggregate `SHA256SUMS` and `SHA512SUMS`,
and its signed Android arm64-v8a APK (`versionCode=4010003`,
certificate `7d601c2b...`) was produced by the protected signer in run
`51190994599`; the universal APK code `4010005` was build-verified but not
published. The complete manual matrix on the tagged commit passed:
Linux `51190970289`, OpenSSL 3.x `51190974980`, OpenSSL 4.x `51190980762`,
OpenBSD `51190985222`, Windows `51190990029`, Android `51190994599`,
Validation `51190964832`, Packaging `51190999793`, Release preparation
`51191005202`, Security `51191011450`, Instrumented OpenSSL TSan
`51191016554`, Agent Knowledge `51191021513` (and CodeQL default setup
`51190957119`). Exact scopes, digests, retained limits and post-publication
provenance are in `docs/release/4.1.0-readiness.md`; `v4.0.0` and its
assets remain historical and must not be moved. Future fixes require a new
immutable `vX.Y.Z` tag on validated `main`.

## Multi-distribution packaging policy (2026-12-23, static)

The distribution surface now includes the common Debian source package for
Debian/Devuan/Ubuntu, AppArmor router/TUI/container profiles, Arch Linux
and Artix Linux (OpenRC/runit/s6/dinit) Pacman recipes, modern Fedora
44/45/Rawhide RPMs, Fedora Atomic/bootc guidance, a native SELinux policy
and an official Linux-only Homebrew tap, plus reproducibility and
compatibility documentation. None of these additions is a new router
release. Keep product version 4.1.0 in `libi2pd/version.h`, the
immutable `v4.1.0` tag/release and historical release records unchanged
until a separately authored and validated release is approved. The
published 4.1.0 artifacts remain historical validated evidence; all new
packaging is **Implemented / static**, **Pending CI compilation** and
**Pending CI tests** until a fresh manual run on the exact published
revision passes.

### Preserved identifiers and paths

Packaging preserves `i2pd`, `i2pd-tui`, the native tools and `i2pdctl`,
package/service identities, the `i2pd` account and `/etc/i2pd`,
`/var/lib/i2pd`, `/run/i2pd`, `/var/log/i2pd`, `/usr/share/i2pd`,
`i2pd.service` and `SyslogIdentifier=open-i2pd` (with `/var/i2pd` on
OpenBSD and prefix `etc`/`var` paths on Homebrew). Do not introduce
`/etc/openi2pd`, `/var/lib/openi2pd` or `/var/log/openi2pd` or rename
persisted paths/units in a packaging change; that requires a separate
migration design with upgrade/rollback tests. `/etc/i2pd/subscriptions.txt`
is a packaged sample; the live daemon subscription path is under the data
directory (`DataDirPath`/`addressbook.subscriptions`), so docs must not
claim the `/etc` sample is live configuration. No package may claim
ownership of `/var` state directories on Fedora/static RPM, and no
`/usr/etc` defaults may be authored by hand for Atomic/bootc.

### Debian, Devuan and Ubuntu

- `debian/` is the common Debian source package for Debian, Devuan and
  Ubuntu: debhelper-compat 13, `3.0 (quilt)` non-native source format, the
  explicit `Build-Depends` floors (CMake 3.24, Ninja, GCC 13/Clang 17,
  Boost.JSON/URL 1.81, OpenSSL 3.0.2, MiniUPnPc 2.2.6), `dpkg-buildflags`
  hardening, `DEB_BUILD_OPTIONS=parallel=N` handling, `RelWithDebInfo`
  debug-symbol split and `I2PD_SERVICE_MANAGER=none`. The package split is
  `i2pd` plus separate `i2pd-tui` with `Breaks`/`Replaces: i2pd (<<
  2.61.0-3)`; splitting `i2pd-tools` on Debian remains an open decision
  (`PKG-027`). `debhelper-compat (= 13)` stays until a debhelper 14 check
  (which adds `dh_installsysusers` to the default sequence) passes.
- `debian/i2pd.install` claims `debian/tmp` payload only; never list source
  `docs/` or `assets/branding` because `dh_install` prefers the source tree
  over `debian/tmp`. `dh_missing --fail-missing`, `dh_installsystemd
  --no-start`, a single `dh_installinit` action via `invoke-rc.d`,
  `dh_apparmor --profile-name=usr.bin.i2pd -pi2pd`, `dh_dwz
  --no-dwz-multifile` and tmpfiles/sysusers installation are required.
- Maintainer scripts: `preinst` only on `install|upgrade` moves a real
  `/var/lib/i2pd/certificates` directory to `.dpkg-old`; `postinst` on
  `configure|reconfigure` idempotently creates the `i2pd` account and
  missing `0700` directories/log files, repairs only root-owned empty
  paths, never resets administrator modes/ownership, never starts the
  service directly and never deletes state; `postrm` removes state only in
  the `purge)` branch. Keep the regular and `contrib/static/debian/`
  maintainer scripts separate; `dh_installinit` owns init cleanup, so do
  not add a second manual `update-rc.d` purge call.
- Devuan compatibility relies on SysVinit and `/etc/default/i2pd`; systemd
  units/snippets are inert, and Devuan lacks the `systemd` binary package.
  The common DEP-8 `systemd` test dependency and `dh_installsysusers`
  `systemd | systemd-standalone-sysusers` relation need non-systemd
  adaptation/guard and validation. Devuan runit uses `update-service --add
  /etc/sv/i2pd`/`/etc/service`/`/etc/runit/runsvdir/default` (not
  `/var/service`); no native runit package is shipped. Devuan Excalibur 6
  (Debian 13 base, mandatory merged `/usr`) is the supported static target;
  Daedalus 5 (Debian 12 base: g++-12, Boost 1.74 without compiled
  `libboost-json-dev`/`libboost-url-dev`) is blocked by the C++23/Boost
  floors. The non-root SysV `/run/i2pd` tmpfs limitation is pending a fix
  and test.
- Ubuntu uses the same `debian/` source. Static metadata reviewed: 24.04
  Noble LTS (g++ 13.2/debhelper 13.14.1/CMake 3.28.3/Boost 1.83), 26.04
  Resolute LTS (g++ 15.2/debhelper 13.31/CMake 4.2.3/Boost 1.90) and 26.10
  Stonking (g++ 15.2/debhelper 14.5/CMake 4.3.4); verify `main`/`universe`
  availability of `libboost-json-dev`/`libboost-url-dev` and other
  dependencies in a clean target container rather than assuming it.
  Ubuntu's `.ddeb` debug-symbol names and Debian `-dbgsym_*.deb` names must
  both be retained; Ubuntu archive `i2pd` is upstream and conflicts with
  these paths. No PPA, Launchpad project or apt repository is published.
- Debian 13 Trixie provides debhelper 13.24.2/default GCC 14.2/Boost 1.83/
  CMake 3.31.6 and satisfies the floors; Debian 12 Bookworm default GCC 12
  does not meet the C++23 floor and requires an unverified newer toolchain
  path; testing/unstable provide debhelper 14.5 and require compat review.

### AppArmor profiles

- Maintain `contrib/apparmor/usr.bin.i2pd` (router) and
  `contrib/apparmor/usr.bin.i2pd-tui` (TUI; package integration/loading
  pending validation) plus the `docker-i2pd` container sample. The Debian
  package loads the router profile through `dh_apparmor`; `apparmor` is
  optional (`Suggests`), and the file is inert when AppArmor is absent.
- The profile model keeps `/etc/i2pd` and `/usr/share/i2pd` read-only,
  `/var/lib/i2pd` `rwk`, `/var/log/i2pd` writable for opt-in file logs,
  `/{var/,}run/i2pd/` runtime/sockets, `mixr` for worker re-exec and
  `flags=(attach_disconnected)`. Worker re-exec uses the same executable
  path, so AppArmor cannot select distinct per-worker profiles without
  daemon hats; do not claim per-worker AppArmor separation or replace `mixr`
  with `mr`.
- Local site rules belong in `/etc/apparmor.d/local/usr.bin.i2pd` (and the
  TUI equivalent), never in the packaged profile. Never switch to complain
  mode, unconfined rules, disable AppArmor or use a broad workaround to
  silence a denial. `apparmor_parser -Q` is syntax-only; enforcing validation
  requires loading on an AppArmor kernel and exercising service/worker/TUI
  paths. No enforcing-kernel validation has passed.

### Arch Linux and Artix Linux (Pacman)

- `contrib/arch/openi2pd/` (stable, published v4.1.0 source asset and real
  SHA-256) and `contrib/arch/openi2pd-git/` (reviewed pinned commit) each
  contain a `PKGBUILD`, paired `.SRCINFO` and README; they use CMake/Ninja,
  split daemon/TUI/tools/documentation payload, `backup=()` for `/etc/i2pd`
  configuration and systemd/sysusers/tmpfiles integration. `openi2pd-git`
  conflicts with the stable set. No AUR or official Arch repository
  publication exists.
- `contrib/artix/openi2pd/` plus the `openi2pd-openrc`, `openi2pd-runit`,
  `openi2pd-s6` and `openi2pd-dinit` packages provide Artix variants
  without requiring systemd/libsystemd as PID 1. Artix archive conventions
  use `i2pd` and `i2pd-{openrc,runit,s6,dinit}` with `init-i2pd`
  provide/conflict markers; openi2pd uses `openi2pd` names with explicit
  conflicts/provides against upstream `i2pd` and between init variants.
  Preserve init paths (`/etc/init.d`+`/etc/conf.d`, `/etc/runit/sv`,
  `/etc/s6/sv`, `/etc/dinit.d`) and service commands (`rc-update`/
  `rc-service`, `sv`, s6/s6-rc, `dinitctl`). Packages must create the
  account/private directories on non-systemd Artix when the init/install
  script is responsible and must not auto-start the service.
- `PKGBUILD`/`.SRCINFO` metadata is a contract with
  `tools/scripts/update-packaging-metadata.pl`: real source version/URL/
  checksum, `pkgrel` increments for packaging-only fixes and resets on a
  new `pkgver`, no arbitrary epoch changes, synchronized split fields and
  regenerated `.SRCINFO`. `backup=()` drives pacman `.pacnew`/`.pacsave`
  behavior; never delete administrator configuration/state automatically.
  `makepkg`, namcap, clean-chroot/VM install, init-service and update tests
  remain pending; no AUR, Arch or Artix repository publication is allowed
  without separate authorization.

### Fedora, SELinux, Homebrew and metadata

- `contrib/rpm/i2pd.spec` (stable) and `i2pd-git.spec` keep package/binary/
  service identities `i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd-selinux` and
  `i2pd-doc`. Both specs use `%global _vpath_srcdir build` with Fedora
  `%cmake`, `%cmake_build`, `%cmake_install`, `%ctest`, `%autosetup`,
  `%license`, `%config(noreplace)` and the systemd scriptlet macros. Do not
  pass `WITH_HARDENING=ON` to duplicate Fedora hardening or disable
  debuginfo/debugsource or post-install scriptlet processing. The stable spec
  pins the published release source archive through
  `contrib/rpm/source.sha256`; manual pre-release RPM CI builds a
  deterministic `git archive` source archive from the current commit and a
  temporary matching SHA-256 manifest without modifying the tracked release
  checksum. Pending static spec fixes include `%tmpfiles_create i2pd.conf`,
  `%{?systemd_requires}`, `desktop-file-validate`, `perl-interpreter`,
  `%{?_isa}`/`hicolor-icon-theme`, docdir ownership/conflicts,
  `Requires(post)` SELinux tooling, `%config` README, `--no-tests=error` and
  the `i2pd-git` snapshot versioning caveat. The prebuilt static RPM is not
  a Fedora policy-compliance claim and remains untested; bundled notices/
  SPDX provenance are pending review.
- RPM payloads are declarative and immutable-system safe: no `/var`
  directory/symlink/ghost payload, no `%pre` `useradd`/`groupadd`, sysusers
  and tmpfiles snippets installed as `/usr/lib/.../i2pd.conf`, and no
  service start on install. TUI, tools, SELinux policy and filtered
  documentation are independent subpackages; no libs/devel or snark
  package exists. Fedora Atomic/bootc guidance must not author `/usr/etc`
  or write `/usr`; `/etc` uses the ostree/bootc three-way merge with the
  `etc.transient` caveat, `/var` persists, bootc images clean package
  residue before `bootc container lint --fatal-warnings`, and package
  installation leaves the unit disabled unless an image explicitly enables
  it. Single-boot VM helpers do not validate rpm-ostree layering/override/
  rollback or bootc upgrade/rollback.
- SELinux policy lives in `contrib/selinux/openi2pd.{te,if,fc}` and is
  packaged by `i2pd-selinux`. It defines `openi2pd_t`, distinct worker
  domains (`openi2pd_supervisor_t`, `openi2pd_log_t`,
  `openi2pd_router_storage_t`, `openi2pd_data_storage_t`,
  `openi2pd_torrent_storage_t`, `openi2pd_network_t`, `openi2pd_signer_t`,
  `openi2pd_reseed_verifier_t`) and `openi2pd_tui_t`. `openi2pd_log_file_t`
  is the log file type, distinct from the log worker domain. Network roles
  have no persistent-write grant; storage roles have no external-network
  grant; the TUI only connects to the TUI socket and terminal. Never add
  unconfined/permissive domains, broad filesystem/network grants,
  `dontaudit` rules or unreviewed `audit2allow` output. The core still
  retains legacy network/state-write authority, so do not claim global
  privilege separation. `openi2pd_core_state_writes=false` previously also
  removed mandatory lock/TUI socket writes; that policy correction is
  pending enforcing validation and must not be used as a write-denial
  claim. Historical run `51415543068` failed on `portcon` module compile and
  RPM `pkgconfig(systemd)`; static corrections await fresh CI.
- `privsep/Worker.cpp` selects the per-role exec context through
  `/proc/self/attr/exec` only when the current SELinux type starts with
  `openi2pd_`; it must fail closed in a confined process and remain a no-op
  elsewhere without allocation after `fork`. Every domain transition must
  include `process2 nnp_transition` because the service and spawn child use
  `no_new_privs`. Custom paths/ports use `semanage fcontext`/`restorecon`
  and `semanage port`, never `chcon`; optional booleans remain disabled by
  default except `openi2pd_bind_unreserved_ports` (random transport port)
  and the documented legacy `openi2pd_core_state_writes`.
- The Linux-only Homebrew formula lives in
  `contrib/homebrew/Formula/openi2pd.rb` and is mirrored in the public tap
  <https://github.com/daviduhden/homebrew-openi2pd>. It must use
  `depends_on :linux` until upstream adds and validates macOS; use release
  source assets and verified SHA-256 checksums, Homebrew prefixes, persistent
  `etc`/`var` paths outside the Cellar, declarative `post_install_steps`
  (never a new `def post_install`), `service do` with the 660 s stop budget,
  `test do`, `livecheck`, `deny_network_access!` and `conflicts_with
  "i2pd"`. Do not add Java or Python, publish unvalidated bottles or
  overwrite existing configuration. Historical run `51415543679` reported
  seven formula style offenses fixed statically; await fresh CI.
- `tools/scripts/update-packaging-metadata.pl` is the maintained core-Perl
  metadata synchronizer for version, RPM specs, source checksum, formula,
  tap copy, OpenBSD tag, Arch/Artix `PKGBUILD`/.SRCINFO, man pages and
  `i2pdctl`; its manual workflow only validates/prepares artifacts or writes
  the workspace and never commits or pushes. New packaging workflows are
  manual-only (`workflow_dispatch`), SHA-pinned, least-privilege and
  artifact-only. Plain containers validate rpmbuild/rpmlint/mock/payload
  rules only; SELinux enforcing, systemd service starts, upgrade
  preservation and rpm-ostree/bootc behavior require a real booted VM,
  whose evidence remains pending until manually executed. Static packages
  and containers may omit AppArmor/SELinux policy; adding policy to them is
  a pending design decision, not security parity.

### Reproducibility, compatibility and required documentation

- Source archive reproducibility (deterministic `git archive` + `gzip -n`
  and matching source checksum) is distinct from binary/package
  reproducibility. Do not claim reproducible binaries: Fedora RPM pins
  `SOURCE_DATE_EPOCH`/build-host/clamped mtimes but lacks two-build
  comparison; Debian/Ubuntu lacks prefix-map/toolchain normalization and
  diffoscope evidence; Arch/Artix lacks snapshot/makepkg.conf pinning;
  Homebrew offline builds are not byte-reproducible bottles; static
  `build-musl.sh`/container images use mutable Alpine/package repositories
  (optional image digest pins are not enough), and `contrib/static/package.sh`
  only honors `SOURCE_DATE_EPOCH` when supplied. Required evidence is pinned
  inputs, normalized prefix maps/epoch, two independent builds and a
  `diffoscope` report uploaded in manual CI.
- `docs/packaging/COMPATIBILITY.md` is the required per-distribution matrix
  (`Distribución | Versión | Arquitectura | Formato | Init | Seguridad |
  Build | Instalación | Ejecución | Actualización`) using explicit statuses
  (`Pending research`, `Design complete`, `Implemented`, `Reviewed
  statically`, `Pending CI`, `Build validated`, `Install validated`,
  `Service validated`, `Full compatibility verified`, `Blocked`). A recipe
  existing does not mean supported; only recorded manual CI evidence may
  advance validation status, and validated 4.1.0 artifacts are historical
  evidence separate from new static packaging.
- Required packaging docs are `docs/packaging/README.md`, `DEBIAN.md`,
  `DEVUAN.md`, `UBUNTU.md`, `APPARMOR.md`, `ARCH.md`, `ARTIX.md`,
  `PACMAN.md`, `FEDORA.md`, `FEDORA-ATOMIC.md`, `SELINUX.md`,
  `HOMEBREW.md`, `REPRODUCIBILITY.md`, `COMPATIBILITY.md` and the
  cross-linked `INIT-SYSTEMS.md` (owned by the init/service documentation
  workstream). Keep build/test/installation commands, paths, booleans,
  ports, package split, tap URL, known limitations and current pending/CI
  status synchronized with implementation and the packaging/CI skills.
- Required compile-free checkers include `tests/check-packaging.cmake`,
  `tests/check-services.cmake`, `tests/check-selinux-policy.cmake`,
  `tests/check-build-system.cmake`, `tests/check-legal-metadata.cmake`,
  `tools/scripts/update-packaging-metadata.pl --check`,
  `tools/scripts/check-doc-links.pl` and `tools/scripts/check-doc-nav.pl`.
  Keep `docs/mkdocs.yml` navigation entries for all packaging pages.
- Historical manual runs `51415543404` (metadata success),
  `51415543679` (Homebrew seven style offenses), `51415543068` (Fedora
  pkgconfig/systemd, SELinux portcon, missing KVM) and `51415564251`
  (service-contract SELinux checker CMake regex and Agent Skills
  perl-portcritic inventory) are recorded in `docs/ci.md` and
  `docs/BUILD-REGRESSIONS.md`. They do not validate the current tree; do not
  invent outcomes for in-progress or unavailable runs and never publish
  packages, bottles, images or repository metadata from a workflow.
- The Docker runtime creates a dedicated `i2pd` group/account, a private
  `0700 /home/i2pd/data` volume, root-owned read-only baked configuration
  and an `umask 077`/`DATA_DIR` entrypoint; OpenBSD keeps
  `share/examples/var/i2pd/subscriptions.txt` root-owned read-only with the
  `_i2pd` `0700` state directory supplying atomic-replace authority. Do not
  claim container runtime, OpenBSD `pkg_add` or service validation without
  manual CI evidence.


## Client, packaging and static-audit parity continuation (2026-12-24, static)

The latest static continuation implements `PROP-2003`, `PROP-2004`,
`PROP-2017`, `PROP-2020`, `PROP-2021`, `PROP-2022`, `PROP-2027`,
`PROP-2029..PROP-2033`, `PROP-2035`, `PROP-2036`, `PROP-2038`,
`PROP-2039`, `PROP-2041..PROP-2044` and the `PROP-2045` audit batch.
All are Implemented / static, Pending CI compilation and Pending CI tests
unless a specific lane below says otherwise; historical 4.1.0 validation
does not validate these changes.

Load-bearing boundaries from this continuation:

- Store/lookup targeting uses the shared `IsUsableStoreTarget` predicate;
  DLM search-reply neighbor selection remains unfiltered. Adaptive
  admission classifies sources explicitly: tokenless direct and
  tunnel-origin stores are unsolicited publications; matched lookup
  replies, updates and reseed bypass. Base SSU2 `HandleAddress` no longer
  contains unreachable PeerTest RouterContext mutation; the effective
  path is `SSU2PeerTestSession`.
- I2CP plain hash HostLookup never auto-blinds. BlindingInfo is stored in
  the router-wide registry and consumed by explicit b33 names, while the
  blinding secret remains separate from the 32-byte auth key. Non-strict
  initial I2CP auth permits DestLookup/GetBandwidthLimits; SAM SEND uses
  0/0/raw-18 per-command defaults rather than CREATE defaults; Streamr
  bursts 1+5 requests at 2 s then 10 s. Direct datagrams accept the 61 KiB
  wire ceiling while SAM limits remain 31744/32768. SAM STREAM FORWARD
  SSL=true fails closed with an explicit error and hostnames resolve
  asynchronously under a generation/weak deadline. SOCKS5 UDP ASSOCIATE
  parses RFC 1928 headers, relays per-datagram I2P-only targets and owns
  its reply map/registration cleanup.
- Streaming counts active New/Open inbound and outbound streams at
  `>= max`; `limitAction=http` emits the Java 429 full response with
  reason-derived Retry-After, custom/503 replies are bounded, port 443
  resets and per-peer over-limit replies drop after three. IRC server
  registration is persistent bounded CRLF framing with 30 s/line limits,
  async 499 errors and ClientContext-wired `ircserver.*` options; IRC
  client tags/PASS/AUTHENTICATE/CAP/USER/PONG/PART/QUIT filtering keeps
  DCC blocked. Address-book IDN canonicalizes xn-- labels and subscription
  scheduling caches fetch timestamps, backs off failed persistence and
  re-arms after future exceptions. Later December 24 fixes add leading-`;`/
  trailing-`#` subscription comments and HTTPS fail-closed without downgrade
  (`PROP-2051`), plus I2CP HostLookup `request.timeout` completion (`PROP-2052`);
  address-book TLS fetching and bounded redirects remain open (`PROP-2040`).
- Ratchet ACK obligations/timestamps commit only after complete wrapping;
  inbound ACK obligations use the dedicated monotonic 600-second bound;
  tag cleanup uses state -> tags -> tagset leaf locking with safe shrink
  and cleanup timers catch exceptions and always rearm. NTP invalid
  offsets fail closed via optional and wrap-aware ordering. Worker
  credentials reject uid 0 and gid 0 and return value snapshots; SELinux
  core capabilities are least privilege and unreadable confined contexts
  fail closed. I2PControl settings stage/validate before apply, share
  dispatch is nonblocking and runtime-only, and restart admission is
  authoritative before success.
- I2PSnark UDP tracker connect is single-flight with bounded pending
  announce queue, tracker peers/HTTP web seeds/comment discovery/DHT
  single announce/SUGGEST/tier -1 are aligned statically. The initial
  Debian/Devuan/Ubuntu, AppArmor, Arch/Artix, Fedora/Mock/SELinux and
  Homebrew static remediation and checker hardening passed the default
  manual packaging matrix on `79cf34a95`; opt-in VM, clean-chroot,
  service-start, enforcing-security and publication lanes remain pending.
- Static checkers under `tools/tests` and `tests/check-*.cmake` must be
  syntax-checked before dispatch. Perl `/x` literals, CMake regex groups,
  `dpkg-query` directory entries and package-name tokens are recurring
  false-positive/defect sources; keep the exact contracts in the owning
  skills.

## Multi-distribution packaging validation (2026-12-24, validated by CI)

Manual runs on code commit `79cf34a95` passed the complete default matrix
after the packaging, Fedora, Arch/Artix and Asio-drain corrections. Recorded
evidence: Linux `51612661346` (reduced no-BitTorrent build, component
install/consumer package, Java interop with OpenSSL 3.x/4.x; optional
system-OpenSSL 3.0 lane not selected), Linux OpenSSL 3.x `51612666995` and
4.x `51612672699` (gcc/clang), OpenBSD `51612678445`, Windows `51612683882`
(MSVC/MSYS2/manual), Android `51612689906` (arm64/x86_64 build/unit; UI and
signing lanes not selected), Validation `51612695801` (source docs, agent
contracts, ASan/UBSan, UBSan, TSan, bounded fuzz; Perl quality not selected),
TSan diagnostic `51612701332`, Packaging `51612650351` (service contracts,
install matrix, static musl, container image, Debian package), Debian
derivatives `51612707008` (Debian stable/testing/unstable, Devuan
stable/testing/unstable, Ubuntu 24.04/26.04/26.10 plus Debian stable upgrade
lifecycle; opt-in Ubuntu upgrade and piuparts not selected), Arch/Artix
`51612639313` (all ten stable/git rows through makepkg/namcap/.SRCINFO/
pacman lifecycle and static init assets; clean-chroot not selected), Fedora
`51612645099` (44/45/Rawhide RPM builds, 211 selected `%check` tests =
203 passed + 8 capability skips with no clean-group rerun, rpmlint, Mock and
SELinux policy compile; opt-in Cloud/Atomic VM jobs not selected), Homebrew
`51614061005` (x86_64/arm64 source validation; an earlier arm64 run
`51612713299` hit a transient `i2pd --version` SIGILL and passed on rerun),
AppArmor/reproducibility `51612724948` (static/parse checks and Debian
two-build package-byte comparison), Packaging metadata `51612719187`,
Security `51612745096`, Agent Knowledge `51612656071`, and CodeQL
`51612638714`.

Skipped optional lanes, service starts, Fedora VM/Atomic/bootc installation,
AppArmor/SELinux enforcing, clean-chroot/piuparts, Ubuntu upgrade rollback,
bottle publication and non-Debian binary reproducibility remain pending or
blocked; do not generalize this run beyond its recorded scope. The matrix was
not warning-free and ran strict-warning inputs off (`CW-DEC24-01..05`); later
commits added coordination-policy/checker changes and December audit
corrections without a fresh manual matrix, so those results validate only the
historical code revision.

## Comprehensive CI and preventive audit continuation (2026-12-24, static)

All accessible GitHub Actions history (1,644 runs) and successful-job
warnings/skips were audited with ten specialist read-only subagents. The
permanent root policy now requires every compile/link error, successful-job
warning, crash, test failure or sanitizer/fuzzer diagnostic to trigger
root-cause analysis, historical evidence review and global equivalent-pattern
search; a correction is not finished merely because its original diagnostic
disappeared. Static corrections cover first-party warnings, I2CP HostLookup/
atomic key installation, SSU2 pool/endpoint, RouterContext COW, NTCP2
length/handshake lifetime, IPC violation/ECHILD/Session-0/OpenBSD-root and
signer cleanup, SAM/Streaming/I2PService/I2PControl/AddressBook/Garlic/datagram
lifetimes, BEP 47 padding/C1/metadata/raw datagram/recovery/SAF boundaries,
Android setup/SAF/ABI/Lint, packaging metadata/install checks and workflow/
checker hardening. All are Implemented / static, Pending CI compilation and
Pending CI tests; `AUDIT-DEC24-10` retains CRY-237 capacity cleansing,
`InitTorrentFiles` disk/service commit split, NET-172 admission/options/socket
ownership, OpenBSD runtime pledge feature floor, device/provider/enforcing/
package runtime evidence and Stream caller-affinity review. No local compiler,
CTest, sanitizer, Gradle, package or workflow was run and no CI evidence is
attributed to these unpublished local changes.

## Interoperability harness and parity alignment (2026-12-24, static)

The current worktree advances `libi2pd/version.h` I2P wire/API version to
`0.9.71`, matching Java 2.14.1 `CoreVersion.PUBLISHED_VERSION` on network ID
2; product version 4.1.0 and historical release artifacts remain `0.9.70`.
All changes in this continuation are Implemented / static, Pending CI
compilation and Pending CI tests; no current-worktree compiler, CTest,
sanitizer, Gradle, Java peer, mixed-router, package or workflow run exists.

Load-bearing rules:

- Manual opt-in gates: `build-linux.yml` `mixed-interop` is gated by
  `java_mixed_interop` (default false) and `check-workflows.pl` pins the
  gate. The job uses loopback only on private network ID 42, disabled
  reseed/proxies/SAM/BOB/TUI/I2PControl, seeded signed RouterInfo files in
  canonical netDb shards, and exact bidirectional I2CP datagram payloads; it
  reads no credentials, starts no web console and makes no public-network
  contact. Never describe it as executed without the manual run.
- Interop verdicts are exact: `tests/interop/check-ctest-verdicts.pl` fails
  on missing, duplicate, unexpected, non-`run`, disabled or
  failure/error/skipped JUnit cases. `interop-vector-peer` links production
  I2NP/I2CP/SAM parsers and runs through `check-vectors.pl --binary` with a
  30-second per-case alarm; accepted I2NP cases can declare
  `checksum_valid:false` (Java fast-reader DatabaseLookup behavior). The
  `i2np-header-bad-checksum` fixture is an accepted typed parse in
  `vectors/valid/`, not a malformed rejection; keep `docs/file-headers.md`
  path/reason synchronized. A passing local static check is not Java
  interoperability.
- Strict RSA verification is the default: `IdentityEx`/`PrivateKeys`
  verify RSA in Java byte-array `SHA*withRSA` DigestInfo mode; pass explicit
  `RSASignatureMode::RawDigest` only for SU3/hash-operand paths and raw
  RouterInfo fixture controls. `RSAVerifier`'s `LegacyAny` constructor
  default is compatibility-only, not the identity publication default.
- Bidirectional identity exchange signs serialized destination bytes with
  Java private keys for Ed25519, P-256, P-384, P-521 and RSA-2048; native
  verification requires canonical identity re-serialization, exact signature
  extent, valid signature and rejects altered signature/destination bytes.
- Reseed trust uses Java's directory split: `.crt` certificates under
  `certificates/reseed`, `.crl` revocations under `certificates/revocations`;
  legacy `.crl` under `certificates/reseed` remains accepted, `.crt` under
  `certificates/revocations` is ignored. Both complete manifests are hashed
  and compared before publication; CRL signatures remain operator-provisioned
  trust, not independently authenticated.
- I2PControl `knownpeers` subtracts the local router (0 stays 0) and
  `i2p.router.net.status[.v6]` maps native RouterStatus plus
  hidden/inbound-TCP/floodfill/fast states to Java `NETWORK_STATUS` ordinals
  0..14 (firewalled warning priority inbound TCP > floodfill > fast).
- Address-book subscriptions treat leading `;` as a full-line comment and
  truncate at `#` anywhere; `https` sources are retained but fail closed
  without plaintext downgrade. TLS fetching and bounded I2P-only redirects
  remain open.
- I2CP HostLookup uses a 15 s default minus 500 ms when above 1.5 s, cancels
  its timer on completion, reports option-specific `LeaseSetLookupFailure`
  only for option requests, and suppresses stale completion.
- Garlic clove `0x10` skips a four-byte delay instruction after mode-specific
  fields in encrypt/decrypt; tunnel-endpoint initial fragments honor `0x04`
  extended options (one-byte length, opaque bytes before fragment size) and
  drop truncated headers. Compact I2NP/NTCP2/SSU2 dates round nearest-second
  half-up and reconstruct as `seconds * 1000 + 500`.
- Torrent rules: HTTP tracker default connection port 80 and explicit URL
  port in `Host` without rewriting stored URLs; UDP dispatch failure returns
  false and enters the failure ladder; peer inactivity is 240 s only for an
  unwanted remote seed, else 480 s, using both send and receive activity;
  legacy BEP 5 PORT type 9 accepts only 1..65534 on established authenticated
  non-private DHT-capable peers with the shared hint throttle. Extension
  handshake omits `metadata_size` without valid info, rejects remote
  `metadata_size` outside 1..8 MiB, emits `p` and `upload_only=1` for partial
  seeds; private announce is primary-only, tracker query parameters merge, and
  initial discovery sends `event=started`. Android minimal magnets allow only
  optional `dn` and matching `xl`.
- Stale tracking corrected by source: `Signer::Sign` is `bool` with
  `Signer::SignVerified` and LocalLeaseSet2/encrypted LeaseSet self-verify
  (`CRY-236` Implemented / static); client MetaLeaseSet resolution `I2P-016`
  is Dropped as not a Java 2.14.1 gap (Java client send paths reject
  MetaLeaseSet with STATUS_SEND_FAILURE_META_LEASESET and do not follow Meta
  entries; native I2CP reports `MetaLeaseSet` status); `FEAT-0001` wire
  version is 0.9.71.
- Open residuals at that time: I2PControl hashed password persistence
  (`PROP-2018`); address-book TLS/redirect implementation (`PROP-2040`);
  HTTP server-tunnel pipelining second-request policy; Streaming
  per-destination access/`limitAction` options; torrent tracker deadlines,
  UDP transaction retransmission/backoff and Java's 1,638,400-byte BEP 9 peer
  ceiling versus the native unified 8 MiB ceiling; Android UI
  `TORRENT-CREATE-V1`/cancel commands; global network/router/verifier
  privilege separation; and Android device/UI, SELinux/AppArmor enforcing and
  package runtime evidence. The listed parity items except global
  separation and runtime/device evidence were implemented statically by the
  2026-12-25 continuation.

## Manual CI triage and interoperability correction (2026-12-24, static)

Manual runs on `76cd4c1e9`, `1b1484553` and `3968f3cd1` exposed concrete
compile and test failures that static review had not seen. Corrections
through `3968f3cd1`, `66e59a18` and `0ab2d8347` are Implemented / static,
Pending CI compilation and Pending CI tests until the final manual matrix
passes on the current revision:

- `check-vectors.pl` stages decoded fixture bytes in a private
  `File::Temp` file; never hand raw `.hex` manifests with comments to a
  production parser. `IdentityExchange.java` signs Java destination wires
  with `KeyGenerator.generateSigningKeys(type)` (CRT-backed RSA key) rather
  than reconstructing a plain key from a key-stream tail.
- The isolated mixed Java/native loopback router disables Java's
  `router.blocklist.enable`: the installer resource blocklist marks
  `127.0.0.0/8` as bogons and makes Java terminate SSU2/NTCP2 before the
  handshake. Wait for Java's RouterInfo to carry both transport addresses
  on the expected ports before seeding, start Java before native, and keep
  the loopback Java peer selectable by advertising a high-bandwidth class
  and interactive session profile.
- `LeaseSetDestination::RequestDestinationForSend` must not move the async
  completion into an unconditional helper lambda before the live
  `boost::asio::post`; deliver the stopped-service failure directly and
  move completion only into the posted handler. This fixes silent dropped
  `NoLocalTunnels` replies and the `test-stream-creation-sync` /
  `test-i2cp-session-lifecycle` timeouts.
- Test fixtures now use the 600 s default POST total hold, run
  `Init` + `ParseCmdline` + `Finalize` before constructing
  `RouterContext` defaults, prove no refusal frame with `MSG_PEEK` EOF
  after endpoint close, pass explicit `uint8_t*` to `TorrentFile::Save`,
  avoid temporary strings in range loops, and construct sized vectors
  directly without the GCC 16 array-bounds false positive. Concurrent
  `RunnableClientDestination` overrides and the unused
  `AddressBookSubscription::m_Book` reference were removed with callers
  updated.
- Evidence is recorded in `docs/ci/COMPILATION-ERRORS.md`,
  `docs/ci/TEST-FAILURES.md`, `docs/ci/REGRESSION-PATTERNS.md` and
  `PROGRESS.md`; historical `v4.1.0` release artifacts and validation are
  untouched. Do not treat an earlier run as validation of the current
  revision.

## Final candidate validation (2026-12-25)

The production/behavior candidate `b41a608d2c85f58bcd3e20dc5fdf95b8a77978ac`
passed the manual matrix on that revision: Linux including the opt-in
mixed-router OpenSSL 3.x/4.x jobs (`51695163784`), Linux OpenSSL 3.x
(`51695167473`) and 4.x (`51695173251`), OpenBSD (`51695179296`), Windows
(`51695185189`), Android arm64/x86_64 unit lane (`51695191305`; UI/signing
opt-in jobs skipped), Validation including ASan/UBSan/TSan and fuzz
(`51695197229`), Packaging and service validation (`51695203165`),
Agent Knowledge (`51695209294`), Security (`51695233704`), Instrumented
OpenSSL TSan (`51695237840`), AppArmor/reproducibility (`51695243740`),
Debian derivatives (`51695256040`), Fedora RPM/Atomic (`51695262086`),
Homebrew (`51695268377`) and Packaging metadata (`51695274390`).
Arch/Artix on `b41a608d2` failed only on namcap 3.6.0 false positives
(`51695249874`): root PATH `/usr/sbin` symlink made `perl` interpreter
ownership unresolved, and namcap cannot infer Artix hook or data-only split
package dependencies.

`8a4566512` and `129e44979262a5e8ea6bc9760df0878f53fffce0` corrected only the
Arch/Artix CI helper and packaging metadata (`contrib/ci/arch-build-test.sh`,
`contrib/artix/openi2pd-runit/PKGBUILD`, `.SRCINFO`, static packaging
checker and documentation); no production C++ source changed. Final
Arch/Artix run `51713849869` on `129e44979` passed all ten package rows
(clean-chroot opt-in skipped), and `129e44979` also passed fresh Packaging
(`51729572711`), Validation (`51729578907`), Agent Knowledge
(`51729584930`), Packaging metadata (`51729590839`) and Security
(`51729597314`) runs. A subsequent documentation/tracking commit records
this evidence without changing executable production sources. Open residuals
remain as listed in the December 24/25 sections and must not be described as
validated without their own platform/device/enforcing evidence.

## Comprehensive parity and hardening continuation (2026-12-25, static)

All changes in this continuation are Implemented / static, Pending CI
compilation and Pending CI tests. This section supersedes earlier open-item
lists for I2PControl hashed credentials, address-book TLS/redirects, HTTP
server pipelining, streaming access/limitAction, tracker deadlines/UDP
retransmission/BEP 9 metadata, Android V1 creation/cancel, CRY-237 and
`InitTorrentFiles`; earlier sections remain historical. No compiler, CTest,
sanitizer, fuzzer, Gradle/device, Java peer, live-network, package, workflow
dispatch, commit or push exists for the current worktree; the historical
4.1.0 and earlier evidence does not validate these changes.

Load-bearing boundaries:

- I2PControl hashed credential: `daemon/I2PControlCredential.h` defines the
  native versioned artifact
  `openi2pd-i2pcontrol-v1 pbkdf2-hmac-sha256 <iterations> <salt> <key>` with
  LF termination, canonical lowercase hex for a 16-byte salt and 32-byte key,
  and iterations 100000..2000000 (default 600000). It is PBKDF2-HMAC-SHA256,
  deliberately not byte-compatible with Java `I2PControl.conf` bcrypt
  (`$2a$10$`), because OpenSSL and LibreSSL provide no bcrypt. Passwords are
  bounded UTF-8 without NUL/C0/C1 controls. A present artifact is the sole
  authority and never falls back to plaintext; legacy `i2pcontrol.password`
  is migration input only while the artifact is absent, with the legacy value
  cleansed after deriving the in-memory credential. A malformed, oversized,
  refused or unreadable artifact fails startup. Password change writes
  atomically through `AtomicWritePrivate` or delegated storage, clears
  tokens, verifies the resulting state on write failure and locks further
  authentication/changes when an ambiguous replacement cannot be reconciled.
  `SettingsSaved` is appended as a Java-compatible boolean result member; the
  default password still requires loopback TCP or a peer-authenticated local
  socket. Never log passwords, derived keys, salt operands or artifact
  contents; cleanse temporary encoded/read buffers.
- I2PControl artifact inventory: `StorageArtifact::I2PControlCredential` is
  kind 14, fixed leaf `i2pcontrol.passwd`, max 1024 bytes, chunk-framed,
  atomic private replacement. The data worker synthesizes the absence marker
  `I2P0` only for ENOENT at that exact leaf; an existing stored file with the
  marker bytes is rejected so absence cannot be spoofed. Registered private
  input class 21 (`i2pcontrol.passwd`, limit 1024) is the only delegated read
  selector for that artifact and is cleansed on return. Sybil persistence
  adds kind 15 `SybilBlocklist` (`sybil-analysis/blocklist-sybil.txt`,
  fixed leaf `blocklist-sybil.txt`, 1 MiB cap, chunked, absence marker
  `SYB0`, class 22) and kind 16 `SybilReport` (canonical
  `sybil-analysis/results/sybil-<uint64>.txt.gz`, 1 MiB cap, chunked,
  class 23; no absence marker). Report listing uses protocol v8 types
  48/49 (newest-first, 1024 output/4096 scan caps); direct mode validates
  the same nested directories with no-follow owner/mode checks and a
  missing results directory is empty success. Installed artifact
  capabilities without a lister fail closed instead of scanning directly.
  Existing artifact kinds 1 RouterInfoCache, 2 PeerProfile, 3
  DestinationKeys, 4 GarlicTags, 5 AddressIdentity, 6 AddressBookState,
  7 AddressEtag, 8 Subscriptions, 9 NetworkPlan, 10 TunnelProfile, 11
  TunnelIdentity, 12 TrafficArchive, 13 FamilyReference, 14
  I2PControlCredential, 15 SybilBlocklist, 16 SybilReport and private
  classes 1 lease-access, 2 managed-server-ports, 3 managed profile, 4
  managed identity, 5 sam.auth, 6 i2cp.auth, 7 sam.crt, 8 i2cp.crt, 9
  tunnel.crt, 10 sam.key, 11 i2cp.key, 12 tunnel.key, 13 family keys, 14
  router cache, 15 profile cache, 16 tunnel-filter.b32, 17 address notes,
  18 private book, 19 traffic-history-v1, 20 family-membership-v1, 21
  i2pcontrol.passwd, 22 sybil blocklist and 23 sybil report stay closed
  and synchronized with `PersistentStorage.h` and the worker.
- Address-book subscription HTTPS: TLS 1.2 minimum, `verify_peer`, SNI and
  hostname verification through the probed DNS-name setter, system trust plus
  operator anchors under `certificates/ssl` (`.crt`/`.pem`/`.cer`/`.der`,
  regular non-symlinks, valid time window, bounded 64 files/256 entries,
  256 KiB per file/1 MiB total, duplicate DER SHA-256 de-duplicated, any
  unsafe/invalid entry fails closed). Redirects follow at most five hops,
  allow only `http`/`https`, reject HTTPS-to-HTTP downgrade, fragments,
  whitespace/controls and oversized/non-I2P targets, normalize dot segments,
  and open a fresh stream for the resolved target. Metadata (ETag,
  Last-Modified, fetch time, entry origin and retry state) remains keyed to
  the original source label/identity; conditional validators go only to the
  original source. Secret paths/queries never reach logs.
- HTTP server tunnel: each request opens a fresh backend with forced
  `Connection: close` (except an accepted upgrade), parses request/response
  framing strictly (Content-Length/Transfer-Encoding conflicts, chunked
  trailers, HEAD/1xx/204/304 bodies, close-delimited one-shot responses,
  gzip non-reuse) and never forwards coalesced bytes raw. Pipelined bytes
  stay in a bounded pending buffer; policy/header rewrite/backend open apply
  per request; keep-alive is bounded by request count (100) and phase
  deadlines (15 s first header, 130 s keepalive header, 60 s response
  header, 300 s I/O idle) with bounded client/backend queues. `keepalive.i2p`
  defaults true; upgrade tunnels raw bytes only after a validated 101.
- Streaming access admission: per-destination `i2cp.enableAccessList`,
  `i2cp.enableBlackList`, `i2cp.accessList` and
  `i2p.streaming.limitAction` (plus existing proxy/shared-destination
  configuration) parse bounded peer lists (64 KiB, 4096 entries, 1024-byte
  tokens; base64/base32 hashes, destinations, `.b32.i2p`, local-only `.i2p`
  names via the address book with no query or clearnet lookup). Access and
  blacklist denials run before every throttle/connection counter and are
  always silent regardless of `limitAction`; with both flags enabled tokens
  join the blacklist and an empty access list denies all; an oversized list
  fails closed. Filter denials honor the effective `limitAction` (including
  HTTP/custom responses) with `Retry-After: 0`; port 443 forces reset except
  explicit drop. Reconfigure updates the destination baseline and existing
  per-port destinations, while a partial reconfigure preserves the current
  access policy. `i2p.streaming.blacklist` is an immutable router-wide
  startup snapshot. Echo/ping dispatch also enforces access and filter
  policy.
- Ratchet inbound NEXT_KEY: only the current inbound ES tagset may be
  ratcheted; a pending next key blocks a second one, requires at least 128
  consumed tags on the current set, publishes the pending pointer before tag
  generation and sends the reverse key only until an authenticated first tag
  of the new set promotes it. The superseded set expires after 30 seconds
  via monotonic shortening that never extends a deadline; out-of-order old
  tags still decrypt briefly, matching pending send splits promote on first
  tag and NSR delivery tokens confirm there. Termination/expiry/cleanup
  release both inbound sets. Keep the separate eight-split/180-second
  pending NSR reply-tagset bound.
- `SecureBytes` (CRY-237): owning byte container that cleanses the complete
  allocated capacity on destruction, clear, assignment, resize/shrink,
  reallocation and move, including allocation-failure paths; capacity beyond
  `size()` is always zero, copies allocate independent storage, moves copy
  into fresh storage and cleanse the source capacity, and operations provide
  the strong exception guarantee with a 16 MiB maximum capacity. `swap`
  exchanges ownership without cleansing; no implicit conversion to
  `std::vector`/`std::string` exists. It now owns
  `PrivateKeys` signing/offline keys, `B33OfflineKeys`, `LocalEncryptionKey`
  private scalars, `Destination::m_LeaseSetSecret`, temporary destination key
  blobs and streaming blinding auth secrets. Residuals remain: compatibility
  `std::string`/`std::vector` secret copies and API parameters (for example
  `ParseLeaseSetSecretOption` string overload, I2CP `I2CPBlindingInfo` auth
  key/secret, SAM/I2CP secret forwarding vectors, configuration/auth
  strings) do not receive a full-capacity guarantee and must be converted or
  kept bounded; the 16 MiB ceiling requires input bounds before conversion.
- I2CP delivery/reliability: outbound status codes cover Java 0..23,
  including BadOptions (12), Overflow (13), LocalLeaseSet (15),
  NoLocalTunnels (16), UnsupportedEncryption (17), DestinationFailure (18),
  BadLeaseSet (19), ExpiredLeaseSet (20), NoLeaseSet (21), MetaLeaseSet (22)
  and Loopback (23); 0 is incoming-only and 1 Accepted is the nonterminal
  admission notice. Reserved SEND flags outside the defined mask return
  BadOptions; reliability hint bits are counted but do not override session
  reliability. `i2cp.messageReliability=none` suppresses every outbound
  status while payload delivery continues. Up to 256 unsettled deliveries
  per session are indexed by CSPRNG token (never colliding with publication
  tokens) and by generation+nonce; each token settles at most once with a
  bounded deadline timer, so late ACK/lookup completions are ignored after
  timeout/failure. ElGamal DeliveryStatus and ratchet ACK correlation
  request/table registration is bounded and rolled back on wrap failure.
  Local destination delivery precedes tunnel readiness and reports
  LocalSuccess/LocalFailure, self-send reports Loopback, missing/expired
  LeaseSet and no-local-tunnel checks report their specific terminal codes,
  and Stop clears pending state without status. Retryable BestEffortFailure/
  NetworkFailure is a client hint, not a second native settlement.
- I2PSnark: HTTP tracker phases use 45 s connect/header, 60 s body
  inactivity reset by chunks and 5 s for a fast stopped connect (keep the
  16-request global cap). UDP tracker follows the Java ladder: 15 s base
  retransmission doubled per consecutive failure to 120 s, at most three
  resends, 60 s overall/45 s reserved connect phase and 5 s fast budget;
  retransmissions reuse the exact transaction ID and bytes, stale replies and
  deadlines retire without rearming, connect timeout/error clears the BEP 15
  connection ID and increments failures, announce timeout keeps a valid
  connection ID, and success resets the ladder. BEP 9 peer metadata has the
  distinct Java ceiling 1,638,400 bytes (100 blocks, derived from
  `MAX_NUM_TORRENT_PIECES * 20 * 5 / 4`); local metainfo parsing, import,
  creation, HTTP metadata fetch and persistence retain 8 MiB, and metadata
  exchange refuses to advertise or accept sizes above the peer cap.
  `InitTorrentFiles` is split: `BuildTorrentInitPlan` runs on the disk worker
  as read-only observation (except POSIX two-link recovery owned by storage),
  while `CommitTorrentInitPlan` on the service validates generation and exact
  live instance before installing resume persistence, paths, payload/part
  capabilities and scratch in one publication, with a single capacity gate
  and disk-queued release of unused scratch handles. Android private-root
  creation supports `TORRENT-CREATE-V1` (single safe basename source, auto or
  power-of-two 16 KiB..64 MiB piece size, public/private, flat one-tier
  trackers or contiguous `tier:URL` rows from 0 without mixing/empty/gaps,
  max 100 records, <=2048-byte tokens, <=4096-byte request line, private
  requires trackers, existing I2P-only creation tracker validator) and a
  separate engine `TORRENT-CREATE-CANCEL` action distinct from SAF creation
  cancel; new Android strings ship in all four catalogs and the existing JNI
  command allowlist is unchanged.
- Live TUI configuration: `CONFIG` stays a read-only snapshot but now reports
  a compiled `action` (`live` or `restart-required`) per allowlisted option.
  `CONFIG-PREVIEW <key> <value>` validates against the typed descriptor
  grammar/bounds, compares the effective runtime value and returns
  current/proposed/action/changed/restart/notice; only valid live changed or
  unchanged values issue a random 32-hex one-time ticket with a 30-second TTL
  and at most 32 stored tickets. `ADMIN CONFIG-APPLY <ticket>` consumes the
  ticket once and requires matching admin-queue generation (start/stop bumps
  it), live revision (successful apply bumps it), live option, normalized
  proposal and unchanged observed runtime value; unknown/replayed/expired/
  stale/refused tickets never call a handler. No-op returns `outcome=noop`.
  Delegation maps only to existing typed live commands (`bandwidth` ->
  Bandwidth, `share` -> Share, `notransit` -> Transit, `loglevel` ->
  LogLevel). There is no generic configuration writer, no file write and no
  process option-map mutation; the TUI prompts for preview/confirmation and
  refuses restart-required edits.
- Reseed and transport parity: the default reseed URL list adds
  `https://reseed.tidepeers.org/` with the new
  `operator_at_tidepeers.org.crt` anchor (OpenBSD PLIST includes it), and the
  renewed `creativecowpat_at_mail.i2p.crt` anchor remains in the reseed
  inventory; `test-su3-bounds` pins both serials and common names. The
  December 25 read-only review observed Java master at `c594169` and upstream
  `openssl` at `711b026c`; no import, merge, cherry-pick or dynamic upstream
  comparison is claimed. Tunnel-pool constructor quantities clamp to 1..16
  while `Reconfigure()` rejects non-positive counts without mutating the
  existing pool. NTCP2 pending admission keeps IPv4 /32 and ordinary IPv6
  /64 but keys Yggdrasil `0200::/7` peers by full /128. SSU2 last-endpoint
  substitution uses a non-creating profile snapshot; profile creation stays
  with netDb/startup.

Prepared regressions and static pins: new `test-addressbook-subscription-tls`,
`test-addressbook-subscription-redirects`, `test-i2cp-delivery-status`,
`test-i2pcontrol-credential`, `test-i2ptunnel-server-http`,
`test-secure-bytes`, `test-tui-live-config` and extended protocol/storage/
ratchet/streaming/torrent/address-book/TUI/Android tests (including
`test-privsep-protocol`, `test-router-storage`, `test-routercontext-update-race`,
`test-datastorage-*`, `test-artifact-storage`, `test-i2pcontrol-parity`,
`test-i2ptunnel-http`, `test-streaming-limitaction`,
`test-eciesx25519-ratchet-session`, `test-ratchet-tag-publication`,
`test-torrents-admission`, `test-torrents-security`,
`test-torrents-engine-interop`, `test-torrents-verify-parity`,
`test-torrent-bencode`, `test-tui-protocol`, `test-tunnelpool-build-backoff`,
`test-ntcp2-handshake-bounds`, `test-addressbook-subscription-cadence`,
`test-i2cp-blinding-info`, `test-i2cp-session-lifecycle`, `test-su3-bounds`
and Android `TorrentControlTest`). `tests/check-control-security.cmake` pins
the new credential, artifact, protocol, ratchet, SecureBytes, streaming,
HTTP keep-alive, subscription TLS/redirect, tracker deadline, BEP 9, torrent
init split and live-config contracts. The full manual matrix (Linux/OpenSSL
3.x/4.x, Windows, OpenBSD, Android unit/UI, Validation/sanitizer/fuzz,
Packaging, Security) remains pending; do not describe any current-worktree
path as compiled or validated.

## December 25e static continuation (2026-12-25, static)

All changes in this continuation are Implemented / partially implemented
static, Pending CI compilation and Pending CI tests; no current-worktree
compiler, CTest, sanitizer, fuzzer, Gradle/device, Java peer, package,
validator or workflow evidence exists. Historical 4.1.0 and earlier matrix
results do not validate these changes.

Load-bearing rules:

- Torrent creation web seeds (`PROP-2015`): `TORRENT-CREATE-V3` adds
  `webSeedCount webSeedURL...` between metadata and source. Validate with
  the shared I2P HTTP authority (max 32 distinct 1..2048-byte URLs, raw
  encoded `url-list` <=16 KiB, private combination rejected) before
  traversal/hashing/admission, emit `url-list` once through top-level extras
  and preserve it on rewrites. Android private-root creation sends V3;
  SAF emits `!openi2pd-saf-meta-v1:` when no seeds exist and
  `!openi2pd-saf-meta-v2:` with `;`-separated valid URLs only when seeds are
  present; all arguments stay <=8192 chars. JNI `buildTorrentMetadata`
  carries a trailing `byte[][] webSeeds`/`jobjectArray` and revalidates.
  Never echo rejected URLs; V1/V2 remain compatible.
- Address-book conflicts (`PROP-2024`): Android reuses the unprefixed
  `REVIEW` path with exact `ADDRESS-CONFLICTS [1..200]` and
  `ADMIN ADDRESS-CONFLICT-ADOPT|KEEP` allowlisting, prefix revision offsets
  29/28, all-or-nothing `RuntimeAdminPolicy.addressConflicts` parsing,
  16 localized strings, JNI admission of AddressConflicts and nonzero
  AdminAddressConflict, and confirmed dialogs bound to captured
  revision/name/offered label. Never accept full destinations/URLs or
  replay rejected commands.
- BlindCache (`PROP-2005`): `secretRequired` is explicit FLAG_SECRET
  presence (empty allowed); non-empty secret requires marker true;
  derivation/decryption fails closed when required secret is empty and
  never derives the unsecreted key. Preserve wire blind types and reject
  unsupported types instead of coercing. `SerializePersisted`/
  `LoadPersisted` implement the Java 8-field file with 64 entries, 64 KiB
  file, 2048-byte line, canonical base64/identity/timestamp checks,
  cleansing and `StateRevision`; the Java file cannot represent an empty
  marker (reload loses it), and milliseconds round at native whole-second
  boundaries. `BlindCache.cpp` performs no file I/O/logging; atomic
  artifact storage/lifecycle wiring remains open.
- LeaseSet receipts (`PROP-2006`): keep receipt metadata in immutable cache
  wrappers, never mutable fields on shared LeaseSet objects. Validate a
  candidate before duplicate receipt merge (native hardening vs Java's
  merge-first order); Java precedence: incoming receivedBy replaces stored
  and suppresses incoming RAR, otherwise RAR ORs, RAP always ORs. Answer
  lookups only for valid/current/public entries received as published;
  reply-only entries survive cap trimming; encrypted-LS2 inner entries use
  all-false receipts; destination cache cap is 750; duplicate/older valid
  pending completion returns the cached LeaseSet. Main NetDb has no pending
  LeaseSet request index yet, so all main-cache stores are classified as
  unsolicited publications; legacy type-21/wire non-ID correlation remain
  open. Future-master 9b12ffe gate (`PROP-2070`) answers only own
  RouterInfo from non-floodfill and cached foreign RouterInfo from
  floodfill within expiry delay.
- Sybil persistence (`PROP-2002`): pure codecs own strict bounded gzip,
  report parse/serialize (4096 entries, 64 KiB line, 16 reasons, canonical
  44-char hash, finite doubles, exact `&#x25;` handling), blocklist
  parse/format/merge (1 MiB, 1024-byte line, 16384 entries, canonical
  literal/hash keys, five-minute grace, no DNS) and retention. Protocol v8
  adds artifact kinds 15/16 (`sybil-analysis/blocklist-sybil.txt`, `SYB0`
  ENOENT-only marker; canonical `sybil-analysis/results/sybil-<uint64>.txt.gz`),
  private classes 22/23, nested no-follow owner/mode validation and
  newest-first list types 48/49 (4096 scan/1024 return); selector ceiling
  is 96 bytes with legacy v6/v7 49-byte/62/8258-byte bounds fenced. Direct
  missing sybil tree is genuine absence; installed artifact capabilities
  without a lister fail closed (no local scan). Daemon options
  `sybil.persistreports`, `sybil.retentionhours` (0 disabled; nonzero
  clamps 1..8760; effective max(age,2*frequency) and 60 s floor),
  `sybil.loadblocklist`, `sybil.persistblocklist` opt in; callbacks are
  worker-only, stop-gated, exception-isolated with count-only logs.
  Loaded keys apply only canonical literal/hash keys with own/reserved/no
  DNS eligibility and existing caps; blocklist merge preserves max expiry
  and refuses malformed/unrepresentable existing files; retention removes
  through artifact I/O only. UI exposure of persisted status and live
  storage/scheduling evidence remain open.
- Identity visual aids (`PROP-2026`): TUI/Android only, on demand, from
  read-only `IDENTITY-ART`/`IDENTITY-ICON` `router|service <ticket>`
  requests with canonical 8 KiB strict responses; ticket-only service
  resolution rejects arbitrary hashes/destinations/keys without echo. TUI
  `i`/`p` renders fixed 11x19 ASCII RandomArt without wrapping with
  fallback/trust wording; Android public-address dialogs show QR,
  selectable address, Canvas `IdenticonView` geometry and monospace
  RandomArt with localized unavailable/trust strings. Never execute
  SVG/WebView/HTML or render a terminal Identicon approximation; visual
  patterns are aids, not identity proof.
- The supervisor approval/pending-validation model and CodeQL push check
  remain authoritative. New tests and checkers stay Prepared / Pending CI
  until a supervisor-approved manual run passes on the published revision.

## December 26 static parity and hardening continuation (2026-12-26, static)

All changes in this continuation are Implemented / static, Pending CI
compilation and Pending CI tests. No compiler, CTest, sanitizer, fuzzer,
Gradle/device, Java peer, package, service, project script, validator,
workflow dispatch, commit or push ran for this worktree; historical 4.0.0,
4.1.0 and earlier runs remain historical evidence only.

Load-bearing boundaries:

- BlindCache persistence uses `StorageArtifact::BlindCacheFile = 17` at the
  fixed root leaf `router.blindcache.dat`, max 64 KiB, chunk-framed, private
  atomic replacement, `BLC0` ENOENT-only absence marker and private input
  class 24. The worker and direct read path reject a stored marker file; an
  installed artifact capability without a reader fails closed and never
  falls back to direct I/O. NetDb loads only after `Start()` establishes
  storage readiness, suppresses writes for that generation after read/parse
  damage, captures entries plus `StateRevision` under one cache lock and
  writes coalesced dirty revisions on its maintenance thread outside the
  cache lock; failed writes retain dirty state and Stop/destructor never
  write. `SerializePersisted` fails closed and clears output for an empty
  required-secret marker instead of emitting an unsecreted line; such
  entries therefore cannot round-trip through Java's file format.
- Main NetDb owns a bounded 4096-entry leaf pending LeaseSet lookup table
  with monotonic non-reused generations, strict deadlines, generation-fenced
  completion/cancellation and restart clearing. LeaseSet storage results
  distinguish Rejected/Installed/Duplicate while public bool APIs stay true
  only for Installed; DatabaseStore receipts derive RAR/RAP from pending
  lookup state (never from reply token/origin) and complete pending state
  only for installed or valid duplicate stores. Main lookup dispatch callers
  remain a residual. I2CP tracks the bounded GetDate client version per
  connection and child sessions, uses Java VersionComparator ordering and
  selects legacy RequestLeaseSet type 21 below 0.9.7 versus variable type 37
  otherwise; wire responses still carry no request generation, so a late
  response during an active successor is inherently ambiguous.
- Inbound NEXT_KEY pending replacement is rejected for 30 monotonic seconds
  from its receive timestamp, after which a fully validated older pending
  tagset may replace it with validate-before-mutate publication; promotion,
  reset and termination clear the timestamp. Reviewed upstream
  `7ef6f67f`/`a45a0000` and Java master `92abed93` also allow a
  non-floodfill router to answer a fresh cached floodfill RouterInfo while
  own/hidden/unreachable/expiry rules remain.
- SSU2 firewall keepalive is a bounded service-thread timer for Unknown or
  Firewalled families with an open port: 30 s window, strict 15 s cutoff,
  four connection-key slices, 3 s short loop (ping need, low capacity or
  floodfill) or 25 s long loop, 256 sessions per tick, and one IPv4 ping per
  tick when collapsing for a published matching-port SSU2 v4 address outside
  symmetric NAT. Pings use one Padding block without immediate ACK, reliable
  state or retransmission; default-preserving non-activity send/receive
  paths keep them out of byte/activity accounting so idle expiry remains
  authoritative. ACK-only replies still refresh activity under the older
  broad rule (documented residual); live timer validation is pending.
- Windows `WindowsWorkerSupervisor::StartMonitor()` is an opt-in single-use
  jthread monitoring idle worker death, refused for the one-shot reseed
  verifier, serialized by monitor-then-lifecycle mutex order and joined
  before lifecycle/channel/container/pipe reset; daemon log/router-storage
  supervisors start and explicitly stop it. `NETWORK_CAPABILITIES` adds
  `FdPassSend` for the Linux stream relay only and `ProcessRole::Admin` is
  an explicit IPC-only row mapped from Windows admin workers; the legacy
  core network+write gap remains explicit.
- Android every router-only JNI entry requires the exact `Router` role via
  `AdmitProcessRole` before state access; claim/query, `getABICompiledWith`,
  SAF broker and isolated SU3 are the closed exemptions. The isolated SU3
  verifier claims `Su3Verifier` and installs the shared no-new-privs/TSYNC
  seccomp sandbox before `InitCrypto(false)`, failing closed; the SAF broker
  uses the same helper. Android SAF AIDL v5 adds bounded broker creation
  jobs (max 2, 8 MiB result in exact 1..16384-byte chunks, 30-minute overall
  deadline, 30 s stall cancel/60 s job fence checked every 5 s, 120 s
  terminal TTL) bound to generation, exact `(uid,pid)`, active control
  endpoint and one-shot token. Provider enumeration/read/hash/encoding runs
  only in `:torrent_storage` under `ioLock`; old-control jobs are canceled on
  rebind, per-call gates recheck grant/control/activity and close returned
  resources on failure, ambiguous operations are never replayed, and job
  failure never retires the broker or unrelated handles. `RouterService`
  holds only the temporary grant lease and epoch-fenced polling/progress.
  Closed SAF v3 metadata envelope preserves contiguous tracker tiers; legacy
  flat/v1/v2 keeps one tracker per tier; UI accepts flat or contiguous
  `tier:URL` rows and 16 KiB..64 MiB power-of-two pieces. JNI
  `buildTorrentMetadataTiered` allows only Router/StorageBroker roles and
  validates matching contiguous tier arrays; `buildTorrentMetadata` is a
  compatibility wrapper. Same-UID containment is not privilege separation;
  an ignoring provider can still hold `ioLock` until it returns.
- Native mail adds read-only POP3 CAPA/STAT/LIST/UIDL/TOP->RETR fallback,
  dot unstuffing, 256 KiB/1024-message/2048-byte-line/70-byte-UIDL bounds,
  bounded sanitized headers and inert attachment descriptors, with no DELE,
  HTML rendering, remote resource fetch, attachment disk write or retained
  credential. MIME multipart helpers must stay qualified in `i2p::mail::detail`.
- Each `torrents` tunnel has session budgets plus config-only
  `torrentdownloadkib`/`torrentuploadkib`/`peerdownloadkib`/`peeruploadkib`
  layers (0 unlimited, max 1048576 KiB/s): staged session -> torrent -> peer
  check/charge with no partial debit, actual block length, cancellation
  retained debit, peer reset on teardown and torrent reset on stop; web
  seeds charge session+torrent only. `limits-v1` stays unchanged; no daemon-
  wide cross-tunnel coordinator or runtime layered-edit UI exists yet.
- Tracker policy defaults to `flat` (Java 2.14.1 announce-all); opt-in
  `trackerpolicy=ordered` is a BEP 12 extension with deterministic tier
  shuffle, active-tier-only dispatch, healthy-tier suppression, monotonic
  tier failure and reset on edit/remove/stop/metadata/start/catalog changes;
  private torrents stay primary-only. `opentrackers` defaults false; true
  adds configured/common trackers only for metadata-validated public torrents
  with explicit trackers (never unresolved magnets/private). Validated
  successful public HTTP/UDP responses admit at most 36 deterministic
  32-byte I2P hashes into the local DHT record on the service thread, with
  self/connected/candidate/private/stopped/removed filtering and unchanged
  TTL/purge/persisted format; local DHT also refuses known inactive/private
  swarms.
- Outbound request filling uses `PeerRequestPipeline` AIMD inside the native
  8..24 negotiated ceiling: zero-target bootstrap, 70/90/130% thresholds
  under the tightest layered limit, unlimited slow start, deterministic
  floor-zero backoff on throttle/expiry/cancel/endgame/Fast reject, applied-
  block advance and stale/duplicate/unmatched completion no-refill. Choke
  resets target, handshake ceiling changes reset maximum, termination resets;
  native 60 s expiry, epoch/tuple leases, Fast tombstones, endgame 8/4 and
  BEP 3 CANCEL remain authoritative. Java differences (5..12/12 default,
  ~7-minute retransmit, torrent-wide rate, random throttle) are documented.
- Local packaging templates add Gentoo/Portage overlay metadata/account/
  one-service ebuild, Nix/NixOS package/module and GNU Guix package/Shepherd
  service templates with no fabricated Manifest/distinfo/lockfile/checksum/
  fetcher/base32 origin, plus Windows contract documentation and blocked
  FreeBSD/macOS records. `scripts/packaging/check-packaging-inventory.pl`
  rejects Python, GNU make, network fetchers, embedded checksums and
  manifest/lockfile artifacts; new docs and recipes stay unpublished and
  pending host validation.
- Static audit corrections qualify mail MIME helpers, separate NetDb
  duplicate-order testing from RAR protection, keep identity visual checks
  to real code forms, and include Sybil persistence/integration tests in the
  focused MSVC lane. `tests/check-control-security.cmake` pins the new
  December 26 source contracts.

Prepared regressions include extended tests for ratchet pending timestamp,
NetDb store/lookup hardening, mail POP3/MIME, I2CP session lifecycle, SSU2
control plane/peertest policy, BlindCache and NetDb persistence/artifact/
data-storage/framing, torrent scheduler/admission/tracker dispatch/DHT
protocol/requests, packaging inventory and service contracts, Android JVM
`TorrentSafCreationTest`/`TorrentSafProtocolTest`/`TorrentControlTest` and
instrumentation `TorrentMetadataJniTest`/`TorrentSafBrokerContractTest`/
`TorrentSafProviderCancellationTest`, plus Windows/Android host/contract
tests. All remain Prepared / Pending manual CI; no current-worktree dynamic
validation exists. Push remains pending while remote CodeQL default setup
is configured.

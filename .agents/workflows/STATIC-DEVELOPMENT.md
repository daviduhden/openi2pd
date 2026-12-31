<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

-->
# Static development

## Permanent priority policy: static-only local work

This policy applies to the coordinator and to every current and future
subagent. It overrides any earlier instruction that suggests local build,
test, script, checker or validator execution.

### No local builds or tests

Do not compile, link, configure a build, or execute tests locally. This
includes, without limitation:

- CMake configure/build and CTest.
- GNU make, BSD make and Ninja.
- Direct Clang, GCC, MSVC or other compiler invocations, including
  `-fsyntax-only` checks.
- Existing test binaries, project binaries, benchmark tools and smoke tests.
- Gradle and Android builds.
- ASan, UBSan, TSan, fuzzing and integration runs.
- Installing dependencies in order to compile or run tests.
- Project scripts, source validators, generators and compile-free checkers;
  prepare them for manual-only GitHub Actions CI instead of executing them
  locally under the static-only local policy.

Do not perform a partial build "just to check" a change. Compilation and all
dynamic validation belong exclusively to manually dispatched GitHub Actions
workflows. Agents may prepare tests, edit CMake and workflows, and perform
read-only static analysis and source inspection without invoking a compiler,
test binary or local project script.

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


## Workflow

For approved parity proposals, prioritize functional equivalence and
bidirectional interoperability with the latest stable I2P Java release
(currently pinned to `i2p-2.14.1`; verify remote refs read-only before
claiming a newer stable target). Keep the audited initial state in
.agents/audits/feature-parity/FEATURE-PARITY.md separate from the implementation status.
Check both caller directions and producer/consumer formats before claiming
protocol equivalence; never declare compatibility or interoperability complete
from source inspection, parser vectors or an earlier revision without
sufficient evidence including the required cross-implementation/manual-CI
validation. Track source comparison, fixture origin and CI checkout by
distinct revisions when they differ.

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

1. Read `.agents/tracking/TODO.md`, `ROADMAP.md`, `.agents/tracking/PROGRESS.md`, the applicable
   `AGENTS.md`/`SKILL.md` instructions, compatibility matrices/registers,
   relevant technical reports, current `git status`/`git diff` and relevant
   historical GitHub Actions results with read-only `gh`.
   Within the active prompt and its coordination plan, launch several
   read-only reconnaissance and investigation subagents before editing any
   implementation change when subagents are available.
2. Inspect the real code and current diff.
3. Implement only the assigned task; keep diffs reviewable.
4. Add or update tests when the component has a test target, prepared for
   manual-only GitHub Actions CI.
5. Use only static analysis, source/documentation inspection and read-only
   Git checks such as `git diff --check`; do not execute local builds, tests,
   project scripts, validators or compiler `-fsyntax-only` invocations.
6. Report:
   - task IDs addressed;
   - files changed;
   - technical decisions;
   - unresolved findings;
   - tests prepared but not run;
   - dynamic validations required.
7. Do not mark a task validated unless the relevant manual CI run executed and
   passed. Local static review is not dynamic validation.


<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

-->
# Validation and regression triage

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

GitHub-managed CodeQL default setup is enabled separately as repository
security scanning (restored 2027-01-02 with explicit user authorization for
`actions`, `c-cpp`, `go`, `java-kotlin` and `ruby`, default query suite). It
may run automatically on pushes or its weekly schedule outside
`.github/workflows`; record and review those automatic CodeQL runs and alerts
separately from manual validation evidence. Repository-owned build and test
workflows remain `workflow_dispatch`-only and must not add automatic triggers.

Every manual entry delegates approval to `reusable-supervisor.yml`. Each
execution job must explicitly depend on the supervisor, check success
and match the current run attempt before any optional input predicate.
Do not use a partial rerun to carry forward approval. See the
[external requirements](../../.agents/audits/ci/SUPERVISOR-APPROVAL.md).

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
`.agents/audits/ci/COMPILATION-ERRORS.md`, `COMPILATION-WARNINGS.md` and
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
under one root-cause entry in `.agents/audits/ci/COMPILATION-ERRORS.md`; distinguish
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


Maintain `AGENTS.md`, `.agents/tracking/TODO.md`, `ROADMAP.md` and `.agents/tracking/PROGRESS.md` as work
progresses. Use the base vocabulary declared at the top of `.agents/tracking/TODO.md`:
`Pending`, `In progress`, `Blocked`, `Implemented / static`,
`Partially implemented / static`, `Pending CI compilation`, `Pending CI tests`,
`CI failure`, `Correction pending`, `Validated by CI` and `Dropped (reason)`.
Qualify a row only when necessary (for example `Historical evidence` or
`Prepared / not executed`).

Never describe a change as compiled, tested or validated until the relevant
manual CI run has passed. Keep regression tasks open while verification is
pending.


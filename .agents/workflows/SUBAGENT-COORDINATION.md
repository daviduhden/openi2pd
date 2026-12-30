<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

-->
# Coordination and handoff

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

Compatible requirements accumulate across messages and sessions. An
explicit request to continue outstanding work brings those earlier
obligations into the active task. Run independent recovered work in
parallel, including implementation and documentation with separate
owners. Apply a later conflicting instruction only to the affected
operation. Never transfer an expired publication or execution grant.
The sequencing rules below apply to independent work still in the queue.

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

- For every implementation task, including small edits, and whenever
  subagents are available, the coordinator MUST launch several specialized
  subagents from the start and use parallel reconnaissance, investigation,
  architecture review, static analysis, dependency discovery, independent
  component implementation, code review, defensive security audit, regression
  detection, platform compatibility review, documentation review,
  independent verification and test/CI analysis as applicable.
- The coordinator SHOULD exploit available concurrency efficiently and use
  focused scopes for small edits, but MUST NOT skip the required
  several-subagent reconnaissance wave, synchronization or full verification
  and integration.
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
  perform authorized Git or release operations under the
  [root instructions](../../AGENTS.md#hard-rules) and [Git policy](GIT-POLICY.md).

### Task registry and tracking

The coordinator MUST maintain an updated runtime registry for the active prompt and
its subagents, including every descendant, with at least: identifier;
objective; owner; dependencies; scope; state; result; pending verifications;
and blockers. States MUST be equivalent to `PENDING`, `RUNNING`, `WAITING`,
`COMPLETED`, `FAILED`, `BLOCKED`, `CANCELLED`, `INTEGRATED` and `VERIFIED`.

Use runtime tools for individual worker states. Keep the durable state in
[TASKS.md](../tracking/TASKS.md). Record the original request, objective,
constraints, owner, exclusive paths, dependencies, priority, disposition,
evidence, risks, acceptance tests, blockers and next action there. Preserve
the coordination and technical states independently. A returned worker
does not imply implementation, review or validation. A superseded or
declined proposal needs a reason and a successor when applicable.

After each significant change and before a handoff, reconcile the register
with the working tree, update [continuation](../tracking/CONTINUATION.md)
and record reusable [decisions](../context/DECISIONS.md). Keep granular
issue evidence in TODO and dated history in PROGRESS. Only public goals
belong in ROADMAP. Never silently remove work. A blocked item leaves all
independent work eligible for assignment. Review every workstream after
each round and reassign available capacity to neglected areas.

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
(3) integration and diff review; (4) independent review of every significant
group by a different specialist; (5) correction and authorized verification; and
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

Root `AGENTS.md` and `.agents/` are the single tool-neutral
instruction sources for Codex-, OpenCode-style and other agent runtimes.
Agents MUST NOT create duplicate `.codex`, `.opencode`, `.claude` or other
tool-specific mirrors or modify global user configuration to implement this
policy. When a runtime exposes different subagent names, queue controls or
agent-closing capabilities, the coordinator MUST adapt through available
equivalent mechanisms, report the environment limitation, and never claim
that an unavailable facility was used. The `openi2pd-agent-coordination`
skill records the operational procedures and scenario checklist for these
tools.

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


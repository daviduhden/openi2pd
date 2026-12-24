<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: agent coordination procedures, scenarios and templates.
-->

# Agent coordination procedures

Use this reference with [`../SKILL.md`](../SKILL.md) and root
[`AGENTS.md`](../../../../AGENTS.md). The
[Sequential prompt execution and subagent coordination](../../../../AGENTS.md#sequential-prompt-execution-and-subagent-coordination)
section is the single normative owner; this playbook supplies operational
records, templates and scenario actions only. If wording differs,
`AGENTS.md` controls. Follow its static-only, authorization, scope, secret
and knowledge-maintenance boundaries without local exception.

Use the active-task reference test in
[Prompt sequencing and classification](../../../../AGENTS.md#prompt-sequencing-and-classification)
for incoming input. When classification remains ambiguous, keep the separate
task queued and continue the active prompt.

## Operating sequence

The suggested sequence mirrors [Phased execution](../../../../AGENTS.md#phased-execution).
Record the current phase in the session registry; stop for approval only at
authorization boundaries named in
[Hard rules](../../../../AGENTS.md#hard-rules).

| Phase | Practical focus | Policy headings |
|---|---|---|
| 1. Parallel reconnaissance | Read-only discovery over independent areas; capture paths, lines, diffs and open questions. | [Mandatory subagent use](../../../../AGENTS.md#mandatory-subagent-use), [Phased execution](../../../../AGENTS.md#phased-execution) |
| 2. Consolidated planning and parallel implementation | Dependency graph, registry, ownership map, assignment prompts and disjoint writers. | [Coordinator responsibilities](../../../../AGENTS.md#coordinator-responsibilities), [File ownership and conflict prevention](../../../../AGENTS.md#file-ownership-and-conflict-prevention), [Task registry and tracking](../../../../AGENTS.md#task-registry-and-tracking) |
| 3. Integration and diff review | Collect reports and diffs, review changes, resolve conflicts and update registry states. | [Coordinator responsibilities](../../../../AGENTS.md#coordinator-responsibilities), [File ownership and conflict prevention](../../../../AGENTS.md#file-ownership-and-conflict-prevention) |
| 4. Independent review | Fresh reviewer scope covering requirements, diffs, regressions, security and prepared checks. | [Phased execution](../../../../AGENTS.md#phased-execution), [Workflow](../../../../AGENTS.md#workflow) |
| 5. Correction and authorized verification | Correction rows, allowed compile-free checks and pending manual CI lanes. | [Failure and blocked work](../../../../AGENTS.md#failure-and-blocked-work), [Permanent priority policy: static-only local work](../../../../AGENTS.md#permanent-priority-policy-static-only-local-work) |
| 6. Finalization | Barrier record, completion record, repository-state check and final response. | [Mandatory synchronization barrier](../../../../AGENTS.md#mandatory-synchronization-barrier), [Completion checklist](../../../../AGENTS.md#completion-checklist), [Background and internal operations](../../../../AGENTS.md#background-and-internal-operations) |

## Task registry template

Use the fields and states owned by
[Task registry and tracking](../../../../AGENTS.md#task-registry-and-tracking).
Keep this in session-internal tracking; record descendants as rows with a
parent reference.

```markdown
| ID | Objective | Owner | Dependencies | Scope (files) | State | Result | Pending verifications | Blockers |
|---|---|---|---|---|---|---|---|---|
| T1 | <deliverable> | <coordinator or agent id> | none | <exact files/globs or read-only area> | PENDING | | | |
| T2 | <deliverable> | <agent id> | T1 | <exact files/globs> | WAITING | | | |
```

| State | Operational use |
|---|---|
| `PENDING` | Accepted or planned; not started or waiting in a later wave |
| `RUNNING` | Owner is actively working or the coordinator is executing it |
| `WAITING` | Waiting on a dependency, subagent result, user answer or authorization |
| `COMPLETED` | Owner reports work done; review and integration still pending |
| `FAILED` | Attempted and failed; needs investigation, correction or reassignment |
| `BLOCKED` | Documented external blocker or missing authorization |
| `CANCELLED` | Explicitly cancelled, superseded or withdrawn; record the reason |
| `INTEGRATED` | Reviewed and integrated into the working result |
| `VERIFIED` | Checked against requirements; pending manual CI remains distinct |

## Subagent assignment prompt skeleton

Pass the `AGENTS.md` policy, this skill/reference, explicit scope and return
format in every assignment. Add task scope and deliverables only; do not add
policy exceptions.

```markdown
Task: <ID and one-sentence objective>

Policy: Read and follow root AGENTS.md, including Mandatory operating policy,
Hard rules, Sequential prompt execution and subagent coordination,
Permanent priority policy: static-only local work and Continuous Agent &
Skills Maintenance, plus .agents/skills/openi2pd-agent-coordination/SKILL.md
and references/coordination-procedures.md. Root AGENTS.md is the single
normative owner; this assignment adds scope and deliverables only.

Active prompt: <active prompt id/summary>. Work only on this task; do not
start, plan or act on later independent prompts.

Write scope: <exact files/directories/globs, or "read-only, no file edits">
Read-only inputs: <files, docs or inspection commands>
Dependencies and shared interfaces: <task IDs, reports, decisions or
coordinator-reviewed interfaces>

Constraints: Follow AGENTS.md static-only local work and Hard rules. No local
compiles, build configuration, tests, sanitizers, fuzzers, package tools,
Gradle or dynamic validators; permitted compile-free checks: <list or none>.
No Git commits, tags, branches, worktrees, pushes or releases. Preserve
preexisting user changes.

Subdelegation: <not permitted | permitted with the policy, scope, tracking
and collection conditions in AGENTS.md Mandatory subagent use>

Deliverable and return format:
- files changed with exact paths/lines;
- technical decisions and static evidence performed;
- errors, uncertainties, blockers and out-of-scope findings;
- proposed tracking rows and pending verifications/manual CI lanes;
- confirmation that no descendant or background operation remains active.

Return the report to the coordinator when complete or blocked. Do not message
the user as the final responder and do not start later independent prompts.
```

## Phase execution record

Capture this record at phase transitions and keep it in the session registry
(or equivalent internal tracking). Policy for each field lives in the linked
`AGENTS.md` headings above.

```markdown
Active prompt: <verbatim summary/objective>
Phase and policy heading: <phase from Operating sequence>
Registry snapshot: <task IDs, owners, states, pending verifications, blockers>
Active subagents and descendants: <id/role/parent/scope/status>
Queued independent prompts (untouched): <none or list>
Findings, decisions and changed files: <paths/lines and references>
Background or internal operations: <owner/status or explicit user exception>
Pending verifications and blockers: <static checks, manual CI lanes, missing input>
Next phase or handoff: <action and owner>
```

## Synchronization-barrier record

Record evidence against the 10 steps in
[Mandatory synchronization barrier](../../../../AGENTS.md#mandatory-synchronization-barrier).
The rows match that section one-to-one; that section owns recursive scope
and prohibitions.

```markdown
| AGENTS step | Record | Evidence / note |
|---|---|---|
| 1. Query the state of every created subagent. | | |
| 2. Wait for all subagents that are still working. | | |
| 3. Collect every result. | | |
| 4. Review every report and diff. | | |
| 5. Resolve detected errors. | | |
| 6. Reassign incomplete work when necessary. | | |
| 7. Integrate all compatible changes. | | |
| 8. Verify the integrated result. | | |
| 9. Confirm that no active subagent associated with the prompt remains. | | |
| 10. Close subagents that are no longer needed when the environment supports it. | | |
```

## Completion record

Use the 17 items in
[Completion checklist](../../../../AGENTS.md#completion-checklist) verbatim.
This table records status only and adds no criterion.

```markdown
| AGENTS checklist item | Status | Evidence / note |
|---|---|---|
| 1 | | |
| 2 | | |
| 3 | | |
| 4 | | |
| 5 | | |
| 6 | | |
| 7 | | |
| 8 | | |
| 9 | | |
| 10 | | |
| 11 | | |
| 12 | | |
| 13 | | |
| 14 | | |
| 15 | | |
| 16 | | |
| 17 | | |
```

## Context-compaction handoff template

Use with
[Long sessions and context compaction](../../../../AGENTS.md#long-sessions-and-context-compaction)
to preserve continuation state through long sessions or compaction.

```markdown
Active prompt (verbatim objective):
Clarifications, extensions and corrections received:
Requirements, constraints and current phase:
Last verified checkpoint and repository-state notes:
Registry snapshot (IDs, owners, states, pending verifications, blockers):
Ownership map and shared interfaces:
Active subagents and descendants (id, role, parent, scope, status):
Dependencies, partial results and decisions:
Background/internal operations and explicit user exceptions:
Queued independent prompts (untouched):
Next action after resume:
```

## Scenario handling

Concrete coordinator actions for the 12 review scenarios. `AGENTS.md`
remains the policy owner for each linked action.

| Scenario | Coordinator action | Policy reference |
|---|---|---|
| Main finishes before subagents | Continue non-overlapping review or integration preparation, update the registry and query active agents; complete the full barrier record before finalizing. | [Mandatory synchronization barrier](../../../../AGENTS.md#mandatory-synchronization-barrier) |
| One subagent much slower | Query status and progress, keep useful independent work moving or wait, and record any bounded strategy check in the phase record. | [Failure and blocked work](../../../../AGENTS.md#failure-and-blocked-work), [Mandatory synchronization barrier](../../../../AGENTS.md#mandatory-synchronization-barrier) |
| Subagent failure during implementation | Collect the report and partial work, preserve valid changes, diagnose instructions or scope, then resume, reassign or complete directly and repeat affected verifications. | [Failure and blocked work](../../../../AGENTS.md#failure-and-blocked-work), [Task registry and tracking](../../../../AGENTS.md#task-registry-and-tracking) |
| Subagent creates descendants | Capture descendant identities and status, asking the parent when unreported; apply the barrier recursively and check ownership. | [Mandatory subagent use](../../../../AGENTS.md#mandatory-subagent-use), [Mandatory synchronization barrier](../../../../AGENTS.md#mandatory-synchronization-barrier) |
| Concurrency limit reached | Keep remaining tasks `PENDING` with dependencies, launch the next wave when slots free and leave queued user prompts untouched. | [Mandatory subagent use](../../../../AGENTS.md#mandatory-subagent-use), [Prompt sequencing and classification](../../../../AGENTS.md#prompt-sequencing-and-classification) |
| Context compaction | Rebuild from the handoff template and last verified checkpoint, recover existing agent statuses before replacements and continue the same prompt. | [Long sessions and context compaction](../../../../AGENTS.md#long-sessions-and-context-compaction) |
| Queued independent prompt | Keep it queued without planning, delegating or starting it; complete the active prompt through the barrier and final response before handling it. | [Prompt sequencing and classification](../../../../AGENTS.md#prompt-sequencing-and-classification) |
| User clarification mid-execution | Apply the active-task reference test, update the active plan, registry and assignments immediately and verify the changed requirement; keep an ambiguous separate task queued. | [Prompt sequencing and classification](../../../../AGENTS.md#prompt-sequencing-and-classification) |
| Two subagents need same file | Pause concurrent writing, choose one writer, keep the other read-only or waiting, hand off after reviewing the prior diff and update registry ownership. | [File ownership and conflict prevention](../../../../AGENTS.md#file-ownership-and-conflict-prevention), [Coordinator / ownership](../../../../AGENTS.md#coordinator--ownership) |
| Independent review finds regression | Open a correction task, preserve valid integrated work, fix in the owning scope or coordinator ownership, repeat affected verifications and re-review. | [Failure and blocked work](../../../../AGENTS.md#failure-and-blocked-work), [Permanent priority policy: static-only local work](../../../../AGENTS.md#permanent-priority-policy-static-only-local-work) |
| Timeout before subagent | Treat the timeout as a progress check, query status and continue waiting with the barrier record; document any strategy change in the phase record. | [Mandatory synchronization barrier](../../../../AGENTS.md#mandatory-synchronization-barrier) |
| User cancels current task | Follow cancellation precedence: stop initiating cancelled work, handle affected subagents and internal operations for cleanup without orphaning them, preserve valid work and report cancellation status; keep the next independent prompt queued until cleanup completes. | [Prompt sequencing and classification](../../../../AGENTS.md#prompt-sequencing-and-classification), [Hard rules](../../../../AGENTS.md#hard-rules) |

## Runtime adaptation notes

Follow
[Tool compatibility and limits](../../../../AGENTS.md#tool-compatibility-and-limits)
as the normative section. Operationally:

- Use root `AGENTS.md` and `.agents/skills/` as shared instruction sources;
  avoid tool-specific mirrors and global configuration.
- Map available runtime controls onto the records here: queue ordering or a
  manual FIFO note, subagent names, status/wait queries, concurrency slots
  and agent-closing support.
- Record unsupported queue, naming, nesting or closure capabilities in the
  task report and adapt through available equivalent mechanisms.
- When subagents are unavailable, apply
  [Mandatory subagent use](../../../../AGENTS.md#mandatory-subagent-use) and
  [Tool compatibility and limits](../../../../AGENTS.md#tool-compatibility-and-limits)
  for limitation reporting and direct static-only continuation.

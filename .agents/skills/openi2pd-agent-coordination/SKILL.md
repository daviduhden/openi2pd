---
name: openi2pd-agent-coordination
description: Use when coordinating sequential user prompts, subagent reconnaissance, disjoint parallel implementation, integration barriers, task tracking or review, excluding subsystem coding, protocol design and CI execution.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation.
Update operational procedures, templates, assumptions and examples when they
change, correct inaccurate guidance and omit one-off execution details.
Report synchronization in the task summary and follow
[AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd agent coordination

## Activate when

Use this skill for queued user prompts, delegated or parallel work,
integration and review finalization. Read [`../../../AGENTS.md`](../../../AGENTS.md)
first: the
[Sequential prompt execution and subagent coordination](../../workflows/SUBAGENT-COORDINATION.md#sequential-prompt-execution-and-subagent-coordination)
section is the single normative owner. This skill and
[`references/coordination-procedures.md`](references/coordination-procedures.md)
provide operational procedures, templates and scenario handling only; where
guidance differs, the `AGENTS.md` policy controls.

Load the reference before planning a multi-prompt or delegated task. Use its
operating sequence, templates and scenario table with the linked `AGENTS.md`
sections.

## Inspect first

- Root `AGENTS.md`: [Mandatory operating policy](../../../AGENTS.md#mandatory-operating-policy),
  [Permanent autonomous development policy](../../../AGENTS.md#permanent-autonomous-development-policy),
  [Sequential prompt execution and subagent coordination](../../workflows/SUBAGENT-COORDINATION.md#sequential-prompt-execution-and-subagent-coordination),
  [Permanent priority policy: static-only local work](../../workflows/STATIC-DEVELOPMENT.md#permanent-priority-policy-static-only-local-work),
  [Hard rules](../../../AGENTS.md#hard-rules),
  [Coordinator / ownership](../../workflows/SUBAGENT-COORDINATION.md#coordinator--ownership) and
  [Continuous Agent & Skills Maintenance](../../../AGENTS.md#continuous-agent--skills-maintenance).
- `.agents/tracking/TODO.md`, `ROADMAP.md`, `.agents/tracking/PROGRESS.md` and the applicable subsystem
  `SKILL.md` files for the active task.
- Applicable compatibility matrices/registers, including
  `.agents/audits/feature-parity/FEATURE-PARITY.md`, `.agents/audits/interoperability/INTEROPERABILITY.md`,
  `docs/torrent/snark-compatibility.md`, `docs/packaging/COMPATIBILITY.md` and
  owning skill references, plus relevant historical GitHub Actions results
  inspected read-only with `gh` before modifying related code.
- `.agents/skills/README.md` for skill selection and ownership boundaries.
- Current `git status --short` and `git diff` as read-only inputs; preserve
  preexisting user changes per [Workflow](../../workflows/STATIC-DEVELOPMENT.md#workflow).
- Reconcile the [cumulative register](../../tracking/TASKS.md), handoff,
  active subagents and actual diff before delegating or integrating.
  Recover earlier compatible tasks into the active scope. Keep later
  independent prompts queued until every result has been integrated.

## Reference sources

- [`references/coordination-procedures.md`](references/coordination-procedures.md)
  - operating sequence, templates, registry fields, barrier/completion
    records, context handoff and scenario handling.
- [Sequential prompt execution and subagent coordination](../../workflows/SUBAGENT-COORDINATION.md#sequential-prompt-execution-and-subagent-coordination)
  - normative policy owned by `AGENTS.md`.
- [Permanent autonomous development policy](../../../AGENTS.md#permanent-autonomous-development-policy),
  [Mandatory operating policy](../../../AGENTS.md#mandatory-operating-policy),
  [Permanent priority policy: static-only local work](../../workflows/STATIC-DEVELOPMENT.md#permanent-priority-policy-static-only-local-work)
  and [Hard rules](../../../AGENTS.md#hard-rules) - scope, static-only,
  secret, Git and release boundaries.
- [Agent skills index](../README.md) - skill inventory and selection.

## Reconnaissance

Use [Permanent autonomous development
policy](../../../AGENTS.md#permanent-autonomous-development-policy),
[Mandatory subagent use](../../workflows/SUBAGENT-COORDINATION.md#mandatory-subagent-use) and
[Phased execution](../../workflows/SUBAGENT-COORDINATION.md#phased-execution) for staffing and
phase order. For every implementation change, including small edits, launch
several read-only investigation subagents across independent areas before
editing and gather the preflight compatibility/Git/`gh` evidence required by
the permanent policy. The reference provides the read-only reconnaissance
record and assignment skeleton. Capture exact paths, line references, current
diffs, constraints and tracking candidates in the registry. If a runtime lacks
a subagent facility, record the limitation per
[Tool compatibility and limits](../../workflows/SUBAGENT-COORDINATION.md#tool-compatibility-and-limits).

## Parallel implementation

Use [Coordinator responsibilities](../../workflows/SUBAGENT-COORDINATION.md#coordinator-responsibilities),
[File ownership and conflict prevention](../../workflows/SUBAGENT-COORDINATION.md#file-ownership-and-conflict-prevention)
and [Phased execution](../../workflows/SUBAGENT-COORDINATION.md#phased-execution) with the reference's
dependency, ownership, assignment and review records. Keep one writer per
component in the registry, sequence shared-interface changes and review
reports and diffs before integration. Descendant work follows
[Mandatory subagent use](../../workflows/SUBAGENT-COORDINATION.md#mandatory-subagent-use) and the
corresponding reference scenario row.

## Conventions

- Treat `AGENTS.md` as the single normative authority; this skill and the
  reference hold operational procedures, templates and scenario handling.
- Apply the permanent continuity rules from `AGENTS.md`: launch several
  read-only investigation subagents first, maintain the centralized
  `MASTER-TODO.md` inventory with `TASKS.md`/`WORKSTREAMS.md`/`DEPENDENCIES.md`,
  recover unfinished compatible tasks before starting new phases, distribute
  independent implementations to exclusive writers, keep implementation,
  static review, prepared tests, validation and interoperability evidence
  distinct, update decisions/skills/tracking, wait for every descendant and
  integration result before finalizing, and advance queued independent
  prompts only after the current prompt has fully terminated.
- Normative execution summary: the coordinator MUST process one independent
  prompt at a time and FIFO when queue control exists; MUST incorporate user
  clarifications/amplifications/corrections immediately and honor explicit
  cancellation/priority changes; MUST NOT anticipate, delegate or mix queued
  prompts, abandon an active prompt for a pending one, or treat a timeout as
  completion. It MUST run phased reconnaissance, implementation, integration,
  independent review, correction and finalization; assign one writer per
  shared file and centralize shared decisions; maintain the task registry
  and context-compaction recovery; check background operations; preserve
  valid failed/blocked work and retry with a changed strategy; and pass the
  ten-step synchronization barrier and 17-item completion checklist before
  the final response. See the 12-scenario table in the reference.
- After context compaction recover the policy, inventory, Git state and
  subagent results and continue from the last integrated point. Do not restart
  the project or abandon earlier fronts because a new prompt arrived. A
  blocked task must not halt independent static work; inverse audits recover
  forgotten tasks, ignored options, empty declarations, unregistered files and
  stale compatibility claims into the inventory.
- Load `references/coordination-procedures.md` before planning. Use its
  registry, assignment, phase, barrier and completion records with the
  corresponding `AGENTS.md` sections.
- Classify input with the active-task reference test in
  [Prompt sequencing and classification](../../workflows/SUBAGENT-COORDINATION.md#prompt-sequencing-and-classification);
  keep an ambiguous separate task queued while continuing the active prompt.
- Keep coordination state in session-internal tracking. Avoid temporary
  repository tracking files, tool-specific mirrors and global configuration;
  see [Task registry and tracking](../../workflows/SUBAGENT-COORDINATION.md#task-registry-and-tracking)
  and [Tool compatibility and limits](../../workflows/SUBAGENT-COORDINATION.md#tool-compatibility-and-limits).
- Apply the
  [synchronization barrier](../../workflows/SUBAGENT-COORDINATION.md#mandatory-synchronization-barrier)
  and use the 17-item
  [completion checklist](../../workflows/SUBAGENT-COORDINATION.md#completion-checklist) directly
  rather than maintaining a second checklist here.
- Repository artifacts remain technical US English; the coordinator writes the
  final user-facing report in Spanish per
  [Permanent autonomous development policy](../../../AGENTS.md#permanent-autonomous-development-policy).
  Subagent reports are internal coordinator inputs.
- Never declare compatibility or interoperability complete without sufficient
  evidence; distinguish static comparison, parser vectors, same-implementation
  tests and controlled cross-implementation/manual-CI runs per
  [Workflow](../../workflows/STATIC-DEVELOPMENT.md#workflow). Never weaken security for
  compatibility.
- Commits, pushes, tags, releases, publications, worktrees and workflow
  execution require explicit authorization in the active prompt for that
  specific operation; never attribute authorship or co-authorship to an agent.

## Known issues and decisions

- Scenario handling lives in the reference's 12-row scenario table and defers
  to `AGENTS.md` when runtime capabilities differ; see
  [Mandatory synchronization barrier](../../workflows/SUBAGENT-COORDINATION.md#mandatory-synchronization-barrier)
  and [Prompt sequencing and classification](../../workflows/SUBAGENT-COORDINATION.md#prompt-sequencing-and-classification).
- The reference context-compaction handoff template records the continuation
  fields required by
  [Long sessions and context compaction](../../workflows/SUBAGENT-COORDINATION.md#long-sessions-and-context-compaction).
- Timeouts and partial results are recorded as progress and state inputs in
  the phase record; normative handling remains in
  [Failure and blocked work](../../workflows/SUBAGENT-COORDINATION.md#failure-and-blocked-work) and
  [Mandatory synchronization barrier](../../workflows/SUBAGENT-COORDINATION.md#mandatory-synchronization-barrier).
- Runtime differences in queue control, subagent naming, concurrency and
  agent closure are handled with the reference adaptation notes under
  [Tool compatibility and limits](../../workflows/SUBAGENT-COORDINATION.md#tool-compatibility-and-limits).
- When coordinating CI failures, warnings, crashes, sanitizer findings or
  historical regressions, assign global equivalent-pattern audits in the same
  active prompt and require root-cause evidence plus regression/inventory
  updates per
  [Mandatory operating policy](../../../AGENTS.md#mandatory-operating-policy);
  never close the task merely because the original diagnostic disappeared.

## Do not

- Do not treat this skill or its reference as a second policy owner; defer
  normative rules, boundaries and authorization to `AGENTS.md`.
- Do not add temporary repository tracking files, `.codex`/`.opencode`
  mirrors or global configuration; follow
  [Tool compatibility and limits](../../workflows/SUBAGENT-COORDINATION.md#tool-compatibility-and-limits).
- Do not substitute the templates for the
  [synchronization barrier](../../workflows/SUBAGENT-COORDINATION.md#mandatory-synchronization-barrier)
  or the
  [completion checklist](../../workflows/SUBAGENT-COORDINATION.md#completion-checklist).
- Do not load this skill as subsystem implementation, protocol design or CI
  execution guidance; use the owning subsystem skill and
  [Workflow](../../workflows/STATIC-DEVELOPMENT.md#workflow).

## Prepare for CI

This skill changes coordination procedure, not runtime code. Prepare focused
regressions and manual-only GitHub Actions checks; do not run local builds,
tests, project scripts, validators or compiler `-fsyntax-only`. Record
prepared compile-free checks, pending manual CI lanes and authorized validation
under
[Permanent priority policy: static-only local work](../../workflows/STATIC-DEVELOPMENT.md#permanent-priority-policy-static-only-local-work).
Keep static implementation, pending CI compilation, pending CI tests and
validated-by-CI evidence distinct, and follow
[Continuous Agent & Skills Maintenance](../../../AGENTS.md#continuous-agent--skills-maintenance)
when editing this skill.

## Tracking

Transient subagent states: `PENDING`, `RUNNING`, `WAITING`, `COMPLETED`, `FAILED`,
`BLOCKED`, `CANCELLED`, `INTEGRATED`, `VERIFIED`.

Use the two durable columns in [TASKS.md](../../tracking/TASKS.md) for
work across sessions. Preserve unresolved proposals and add the reason
for any replacement. Before compaction, record exclusive paths, completed
edits, reviewer findings, unresolved dependencies and the next step.
Use spare capacity on unrelated work inside the active program. Verify
the actual consumer paths before treating a worker report as integrated.

Reconcile the [coverage matrix](../../tracking/WORKSTREAMS.md) on every
change in active IDs, area membership or technical state. Count each
package once in each applicable row. Do not add rows together or treat
prepared cases as passed. The manual `test_workstreams.t` contract can
detect arithmetic and membership errors. It cannot verify the claims in
the evidence column. Keep evidence, authorization and assignments separate.

Maintain objective progress, dependencies, owners, results, pending
verifications and blockers in the session registry using the reference
template and
[Task registry and tracking](../../workflows/SUBAGENT-COORDINATION.md#task-registry-and-tracking).
Use the [tracking status vocabulary](../../workflows/CI-POLICY.md#tracking-states) for
progress reports. Repository `.agents/tracking/TODO.md`, `ROADMAP.md`, `.agents/tracking/PROGRESS.md` and
applicable compatibility matrices/registers remain coordinator-owned under
[Continuous Agent & Skills Maintenance](../../../AGENTS.md#continuous-agent--skills-maintenance);
subagents report proposed rows. Update them with affected docs and Agent Skills
after every significant progress. Keep static implementation, pending CI
compilation, pending CI tests and validated-by-CI evidence distinct.

## References

- [Coordination procedures, scenarios and templates](references/coordination-procedures.md)
- [Sequential prompt execution and subagent coordination](../../workflows/SUBAGENT-COORDINATION.md#sequential-prompt-execution-and-subagent-coordination)
- [Continuous Agent & Skills Maintenance](../../../AGENTS.md#continuous-agent--skills-maintenance)
- [Agent skills index](../README.md)

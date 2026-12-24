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
[Sequential prompt execution and subagent coordination](../../../AGENTS.md#sequential-prompt-execution-and-subagent-coordination)
section is the single normative owner. This skill and
[`references/coordination-procedures.md`](references/coordination-procedures.md)
provide operational procedures, templates and scenario handling only; where
guidance differs, the `AGENTS.md` policy controls.

Load the reference before planning a multi-prompt or delegated task. Use its
operating sequence, templates and scenario table with the linked `AGENTS.md`
sections.

## Inspect first

- Root `AGENTS.md`: [Mandatory operating policy](../../../AGENTS.md#mandatory-operating-policy),
  [Sequential prompt execution and subagent coordination](../../../AGENTS.md#sequential-prompt-execution-and-subagent-coordination),
  [Hard rules](../../../AGENTS.md#hard-rules),
  [Coordinator / ownership](../../../AGENTS.md#coordinator--ownership) and
  [Continuous Agent & Skills Maintenance](../../../AGENTS.md#continuous-agent--skills-maintenance).
- `TODO.md`, `ROADMAP.md`, `PROGRESS.md` and the applicable subsystem
  `SKILL.md` files for the active task.
- `.agents/skills/README.md` for skill selection and ownership boundaries.
- Current `git status --short` and `git diff` as read-only inputs; preserve
  preexisting user changes per [Workflow](../../../AGENTS.md#workflow).
- The current session task registry, plan and active subagent list before
  delegating or integrating work.

## Reference sources

- [`references/coordination-procedures.md`](references/coordination-procedures.md)
  - operating sequence, templates, registry fields, barrier/completion
    records, context handoff and scenario handling.
- [Sequential prompt execution and subagent coordination](../../../AGENTS.md#sequential-prompt-execution-and-subagent-coordination)
  - normative policy owned by `AGENTS.md`.
- [Mandatory operating policy](../../../AGENTS.md#mandatory-operating-policy)
  and [Hard rules](../../../AGENTS.md#hard-rules) - scope, static-only,
  secret, Git and release boundaries.
- [Agent skills index](../README.md) - skill inventory and selection.

## Reconnaissance

Use [Mandatory subagent use](../../../AGENTS.md#mandatory-subagent-use) and
[Phased execution](../../../AGENTS.md#phased-execution) for staffing and
phase order. The reference provides the read-only reconnaissance record and
assignment skeleton. Capture exact paths, line references, current diffs,
constraints and tracking candidates in the registry. If a runtime lacks a
subagent facility, record the limitation per
[Tool compatibility and limits](../../../AGENTS.md#tool-compatibility-and-limits).

## Parallel implementation

Use [Coordinator responsibilities](../../../AGENTS.md#coordinator-responsibilities),
[File ownership and conflict prevention](../../../AGENTS.md#file-ownership-and-conflict-prevention)
and [Phased execution](../../../AGENTS.md#phased-execution) with the reference's
dependency, ownership, assignment and review records. Keep one writer per
component in the registry, sequence shared-interface changes and review
reports and diffs before integration. Descendant work follows
[Mandatory subagent use](../../../AGENTS.md#mandatory-subagent-use) and the
corresponding reference scenario row.

## Conventions

- Treat `AGENTS.md` as the single normative authority; this skill and the
  reference hold operational procedures, templates and scenario handling.
- Load `references/coordination-procedures.md` before planning. Use its
  registry, assignment, phase, barrier and completion records with the
  corresponding `AGENTS.md` sections.
- Classify input with the active-task reference test in
  [Prompt sequencing and classification](../../../AGENTS.md#prompt-sequencing-and-classification);
  keep an ambiguous separate task queued while continuing the active prompt.
- Keep coordination state in session-internal tracking. Avoid temporary
  repository tracking files, tool-specific mirrors and global configuration;
  see [Task registry and tracking](../../../AGENTS.md#task-registry-and-tracking)
  and [Tool compatibility and limits](../../../AGENTS.md#tool-compatibility-and-limits).
- Apply the
  [synchronization barrier](../../../AGENTS.md#mandatory-synchronization-barrier)
  and use the 17-item
  [completion checklist](../../../AGENTS.md#completion-checklist) directly
  rather than maintaining a second checklist here.

## Known issues and decisions

- Scenario handling lives in the reference's 12-row scenario table and defers
  to `AGENTS.md` when runtime capabilities differ; see
  [Mandatory synchronization barrier](../../../AGENTS.md#mandatory-synchronization-barrier)
  and [Prompt sequencing and classification](../../../AGENTS.md#prompt-sequencing-and-classification).
- The reference context-compaction handoff template records the continuation
  fields required by
  [Long sessions and context compaction](../../../AGENTS.md#long-sessions-and-context-compaction).
- Timeouts and partial results are recorded as progress and state inputs in
  the phase record; normative handling remains in
  [Failure and blocked work](../../../AGENTS.md#failure-and-blocked-work) and
  [Mandatory synchronization barrier](../../../AGENTS.md#mandatory-synchronization-barrier).
- Runtime differences in queue control, subagent naming, concurrency and
  agent closure are handled with the reference adaptation notes under
  [Tool compatibility and limits](../../../AGENTS.md#tool-compatibility-and-limits).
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
  [Tool compatibility and limits](../../../AGENTS.md#tool-compatibility-and-limits).
- Do not substitute the templates for the
  [synchronization barrier](../../../AGENTS.md#mandatory-synchronization-barrier)
  or the
  [completion checklist](../../../AGENTS.md#completion-checklist).
- Do not load this skill as subsystem implementation, protocol design or CI
  execution guidance; use the owning subsystem skill and
  [Workflow](../../../AGENTS.md#workflow).

## Prepare for CI

This skill changes coordination procedure, not runtime code. Record prepared
compile-free checks, pending manual CI lanes and authorized validation under
[Permanent priority policy: static-only local work](../../../AGENTS.md#permanent-priority-policy-static-only-local-work).
Keep static implementation, pending CI compilation, pending CI tests and
validated-by-CI evidence distinct, and follow
[Continuous Agent & Skills Maintenance](../../../AGENTS.md#continuous-agent--skills-maintenance)
when editing this skill.

## Tracking

Task-registry states: `PENDING`, `RUNNING`, `WAITING`, `COMPLETED`, `FAILED`,
`BLOCKED`, `CANCELLED`, `INTEGRATED`, `VERIFIED`.

Maintain objective progress, dependencies, owners, results, pending
verifications and blockers in the session registry using the reference
template and
[Task registry and tracking](../../../AGENTS.md#task-registry-and-tracking).
Use the [tracking status vocabulary](../../../AGENTS.md#tracking-states) for
progress reports. Repository `TODO.md`, `ROADMAP.md` and `PROGRESS.md` remain
coordinator-owned under
[Continuous Agent & Skills Maintenance](../../../AGENTS.md#continuous-agent--skills-maintenance);
subagents report proposed rows. Keep static implementation, pending CI
compilation, pending CI tests and validated-by-CI evidence distinct.

## References

- [Coordination procedures, scenarios and templates](references/coordination-procedures.md)
- [Sequential prompt execution and subagent coordination](../../../AGENTS.md#sequential-prompt-execution-and-subagent-coordination)
- [Continuous Agent & Skills Maintenance](../../../AGENTS.md#continuous-agent--skills-maintenance)
- [Agent skills index](../README.md)

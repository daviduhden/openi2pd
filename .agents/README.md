<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Agent workspace

Everything here is public in Git. Keep credentials, raw incident logs and
private reports out of this tree. Human documentation lives under
[`docs/`](../docs/README.md); operational instructions, tracking, audits,
knowledge and skills live under `.agents/`. Do not copy agent prompts,
session logs or validation-authorization procedures into human guides; keep
technical facts in the appropriate human guide and link rather than hiding
them. Read progressively: root policy and handoff first, then only the
matching context, tracking row, skill and reference required by the active
task instead of loading every historical ledger.

## Resume in this order

1. Read [root policy](../AGENTS.md), then the [handoff](tracking/CONTINUATION.md)
   and the [centralized master inventory](tracking/MASTER-TODO.md), including
   [dependencies](tracking/DEPENDENCIES.md). Reconcile the
   [master work register](tracking/TASKS.md) with the actual branch, diff,
   untracked files and any live assignments before planning. Compatible
   unfinished requests remain active after interruptions.
2. Select the affected [project boundaries](context/PROJECT.md),
   [architecture](context/ARCHITECTURE.md), [objectives](context/OBJECTIVES.md),
   [decisions](context/DECISIONS.md), [constraints](context/CONSTRAINTS.md)
   and [reference pins](context/REFERENCES.md). For trust boundaries,
   process capability, IPC and platform isolation use the
   [security register](security/README.md).
3. Find the task ID in [TODO](tracking/TODO.md). Read only matching
   [progress entries](tracking/PROGRESS.md), [audits](audits/README.md)
   and [lessons](knowledge/README.md). Check [priorities](tracking/PRIORITIES.md)
   and [blockers](tracking/BLOCKERS.md).
4. Select [skills](skills/README.md). Use [coordination](workflows/SUBAGENT-COORDINATION.md)
   for ownership, parallel reconnaissance, integration and the final barrier.
5. Apply [static development](workflows/STATIC-DEVELOPMENT.md) and
   [CI triage](workflows/CI-POLICY.md). Match [pending validation](tracking/PENDING-VALIDATIONS.md)
   to [approval scope](workflows/SUPERVISOR-APPROVAL.md). Finish with
   [knowledge maintenance](workflows/MAINTENANCE.md).
6. Consult [Git policy](workflows/GIT-POLICY.md) and [release policy](workflows/RELEASE-POLICY.md)
   before publication work. Prior authorizations expire with their task.

The [archive](archive/README.md) contains historical evidence. If it
disagrees with current code, inspect the relevant revision and update
the current owner. Leave the historical outcome intact.

## Where to record a change

| Question | Primary record | What to keep |
|---|---|---|
| What is active across sessions? | [Tasks](tracking/TASKS.md) | Origin, scope, owners, dependencies, exact next step and resolution |
| Which areas still need attention? | [Workstreams](tracking/WORKSTREAMS.md) | Count each active ID once per affected area and keep technical evidence distinct from coordination |
| What is the detailed subsystem backlog? | [TODO](tracking/TODO.md) | Granular IDs, acceptance criteria and links to the original evidence |
| What changed? | [Progress](tracking/PROGRESS.md) | Revision, decision and evidence for the same ID |
| What still needs execution? | [Pending validations](tracking/PENDING-VALIDATIONS.md) | Exact revision, job, platform and uncovered scenarios |
| Where should work resume? | [Continuation](tracking/CONTINUATION.md) | First unresolved decision and links to the records above |
| What are the security boundaries and platform controls? | [Security register](security/README.md) | Trust boundaries, process matrix, IPC contracts, privacy, platform capabilities and pending security validation |

Keep durable file assignments and pending review in the master register.
Use runtime state for individual worker turns. A completed worker can
return a partial implementation. Keep the row until a documented disposition.
After all reviewers finish, transfer durable findings to their owners.
Keep unresolved hypotheses separate from confirmed behavior in public guides.

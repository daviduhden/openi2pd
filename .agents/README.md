<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Agent workspace

Everything here is public in Git. Keep credentials, raw incident logs and
private reports out of this tree.

## Resume in this order

1. Read [root policy](../AGENTS.md), then the [handoff](tracking/CONTINUATION.md).
   Inspect the actual branch, local diff and earlier work before planning.
2. Select the affected [project boundaries](context/PROJECT.md),
   [architecture](context/ARCHITECTURE.md), [objectives](context/OBJECTIVES.md),
   [decisions](context/DECISIONS.md), [constraints](context/CONSTRAINTS.md)
   and [reference pins](context/REFERENCES.md).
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

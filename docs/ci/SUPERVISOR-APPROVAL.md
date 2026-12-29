<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Reviewing a validation campaign

Only a supervisor may authorize a run. Before dispatch, record the full
published commit, workflow revision, inputs, [Java revision](../parity/reference.md),
platforms, dependencies, expected evidence and time limits. Treat every
rerun as a separate decision. Keep signing and publication outside this plan.

## Linux prerequisites

The six execution jobs in `build-linux.yml` depend on `supervisor`.
This first job has no checkout and no token permissions. It compares
`LINUX_VALIDATION_SHA` with the dispatch SHA. A missing or mismatched
value fails the job. A matching value alone proves no human decision.

Before using this workflow an administrator must configure
`validation-supervisor` for the reviewed branch, require independent
reviewers, prevent self-review and disallow bypass. Set the exact full
lowercase SHA as an environment variable under that environment's Actions
configuration variables. Exclude repository and organization fallbacks
with this name. A separate operator dispatches the selected campaign.
A reviewer checks the run, SHA and inputs before allowing the gate.
Retire the variable after the campaign. Do not retry individual execution
jobs using stale approval. See [GitHub environment rules](https://docs.github.com/en/actions/reference/workflows-and-actions/deployments-and-environments).

The environment was absent at inspection. Until its rules are independently
confirmed, keep Linux validation blocked. Other workflows still depend on
supervised manual dispatch and external access controls. Verify managed
scanning separately before publishing code. A manual workflow file cannot
disable default CodeQL analysis on push.

Review all [required evidence](PENDING-VALIDATIONS.md) before accepting
a result. A skipped case, unavailable provider or missing artifact remains
unresolved.

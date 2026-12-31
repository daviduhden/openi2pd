<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Reviewing a validation campaign

Only a supervisor may authorize a run. Before dispatch, record the full
published commit, workflow revision, inputs, [Java revision](../feature-parity/reference.md),
platforms, dependencies, expected evidence and time limits. Treat every
rerun as a separate decision. Keep signing and publication outside this plan.

## Protect the review job

All manual entries depend on `.github/workflows/reusable-supervisor.yml`.
The review job requests no token permissions, checks out no sources and
accepts only a manual caller. Its environment requires configuration
outside the repository. During the December 30, 2026 inspection,
`validation-supervisor` exists but has no protection rules
(`prevent_self_review` is not enabled and `can_admins_bypass` is `true`).
The repository-level `VALIDATION_WORKFLOW` and `VALIDATION_SHA` variables
are set to `build-linux.yml` and
`d309dd6ef8da1d821c13eb0cacbd357e8b04bb48` instead of being defined in
the environment for a selected campaign. Keep validation blocked and do
not dispatch a campaign until the administrator confirms every protection
below and replaces those variables for the approved candidate.

1. Restrict changes to workflow files, access to dispatch and deployments
   to reviewed branches. Configure `validation-supervisor` with independent
   required reviewers, prevention of self-review and bypass disabled.
   A separate operator dispatches the selected campaign. Check the
   [GitHub environment rules](https://docs.github.com/en/actions/reference/workflows-and-actions/deployments-and-environments)
   for the repository's plan. If these controls are unavailable, leave
   the campaign pending.
2. Reserve the environment for one campaign at a time. Define the
   [Actions configuration variables](https://docs.github.com/en/actions/reference/workflows-and-actions/variables#configuration-variable-precedence)
   below **only in that environment**. Remove organization or repository
   variables with the same names. Do not populate them from dispatch inputs.

## Select the approved revisions

| Variable | Reviewed value |
|---|---|
| `VALIDATION_WORKFLOW` | Exact entry file name, such as `build-linux.yml`, with no path |
| `VALIDATION_SHA` | Published source commit as 40 lowercase hexadecimal characters |
| `VALIDATION_WORKFLOW_SHA` | Optional exact workflow commit for a Windows rebuild of a different reviewed source commit. Otherwise leave unset. |

Review the run ID, attempt, caller, source, workflow commit, inputs and
selected jobs before approval. For Android, signing needs separate
authorization and protection by `android-openi2pd-release`. Keep the
variables available until the review job finishes, then retire them.
Record who reviewed the run and which checks actually ran. A matching
variable, a job name or a deployment record cannot establish independent
review.

For a Windows rebuild, resolve the published tag to its commit first.
Use that full SHA for both `source_ref` and `VALIDATION_SHA`. Dispatch
from the reviewed `main` revision and record its full SHA separately in
`VALIDATION_WORKFLOW_SHA` if it differs. All three Windows jobs check the
source checkout before using it. When the commits differ, MSVC builds
the default targets of the approved source and runs the same CTest
filter. Compare the cases in `ctest-msvc.xml` with that release. For
example, the six newer TUI tests and `test-torrent-grant` are absent
from `v4.2.0`. Results for that tag cannot validate a later revision.
The Clang64 job uses the compiled manual from the same attempt and
checks its artifact ID and SHA-256. After tests
and installation, it loads the bundler from the reviewed workflow commit.
Compare the ZIP name and the `commit` field in `BUILDINFO` with the source
SHA. Record the workflow SHA alongside the artifact.

## Reruns and evidence

Each execution job requires the successful supervisor output for its own
[run attempt](https://docs.github.com/en/actions/reference/workflows-and-actions/variables).
The gate publishes the attempt only after checking the [caller context](https://docs.github.com/en/actions/reference/workflows-and-actions/reusing-workflow-configurations)
and both revisions. GitHub [retains outputs from jobs omitted from a rerun](https://docs.github.com/en/actions/how-tos/manage-workflow-runs/re-run-workflows-and-jobs).
A job that receives an earlier attempt must skip execution. Treat that
skip as missing evidence. A new attempt requires a new supervisor
decision. Use a fresh manual dispatch for any change of inputs or source.

Before publishing code, check managed scanning separately. A manual
workflow file cannot disable default CodeQL analysis on push.

Review all [required evidence](PENDING-VALIDATIONS.md) before accepting
a result. A skipped case, unavailable provider or missing artifact remains
unresolved.

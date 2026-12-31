<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: CI supervisor approval model.
-->

# Supervisor approval model

All repository-owned GitHub Actions workflows are manual-only. A
`workflow_dispatch` run is an explicit human decision; agent sessions do
not dispatch, rerun, cancel or watch workflows unless the active prompt
explicitly authorizes that specific operation for that run. Repository workflows
have no automatic push trigger, but GitHub-managed features such as
CodeQL default setup can still react to a push; check that external
configuration before publishing (see below). Dedicated `reusable-*.yml`
workflows may declare `workflow_call` only when a manual entry workflow
invokes them.

## Roles

- **Development agents** investigate, implement, review statically, write
  regression tests and workflows and update documentation. Commits, pushes,
  tags, publications and workflow mutations require explicit authorization in
  the active prompt for that specific operation; authorization never carries
  over to another prompt. They never run compilers (including
  `-fsyntax-only`), build configuration, tests, sanitizers, fuzzers, Gradle,
  package managers, project scripts, validators, generators or validation
  workflows locally.
- **Supervisor** selects the workflow, exact commit SHA, inputs,
  platform matrix, external Java reference revision and timeout, then
  approves and evaluates the dynamic evidence. An earlier approval is
  valid only for the recorded run and revision.
- **GitHub environment reviewers** hold the remote execution gate for
  jobs that consume protected environments or signing credentials. The
  `android-openi2pd-release` environment already requires an explicit
  reviewer and branch policy for Android signing.

## Remote configuration required outside the repository

A local workflow file cannot create or prove GitHub environment rules.
An administrator must configure the following in repository settings
before a protected validation campaign:

1. Protect `validation-supervisor` for every manual campaign and
   `android-openi2pd-release` separately for signing. Require named
   reviewers, disallow self-review and bypass, and restrict deployments
   to reviewed branches. Confirm the [per-campaign variables](../../.agents/audits/ci/SUPERVISOR-APPROVAL.md)
   and recorded run attempt. A missing protection blocks dispatch.
2. Keep signing secrets, release tokens and any provider credentials
   scoped only to the isolated environment or job that needs them. Never
   pass secrets to build, test or checkout steps.
3. Protect `main` against force pushes, deletion and unreviewed branch
   changes. Do not add automatic `push`, `pull_request`, `schedule`,
   `workflow_run` or `repository_dispatch` triggers.
4. Confirm the selected workflow, SHA and input values in the approval
   record before a reviewer approves the environment gate. Environment
   approval does not itself change the workflow conclusions; the
   supervisor still reviews the uploaded logs, JUnit reports and
   artifacts.

The repository cannot verify these remote settings from static source
inspection. Record them as externally pending until an administrator
confirms them with read-only GitHub metadata inspection.

### GitHub-managed security scanning and push safety

Repository workflows being manual-only does not by itself prove that a
push starts no automatic validation. GitHub-managed features can create
events outside `.github/workflows/`. At the 2026-12-25 review the remote
**CodeQL default setup** was configured (`state=configured`, languages
`actions`, `c-cpp`, `go`, `java-kotlin`, `ruby`, weekly schedule). A push
therefore created an automatic CodeQL `dynamic` run. That setting is
administrator-owned and outside repository write scope: never disable or
change it without independent authorization. Before pushing, check it
with read-only `gh api repos/<owner>/<repo>/code-scanning/default-setup`.
If automatic scanning remains configured and the current instruction
requires a push with no automatic execution, leave the commits local and
document the pending push instead of claiming a manual-only guarantee.
Rechecked read-only on 2026-12-26: default setup then reported
`state=configured` with languages `actions`, `c-cpp`, `go`, `java-kotlin`
and `ruby`, weekly schedule. On 2026-12-31, with explicit user authorization,
default setup was changed to `state=not-configured`; a read-only GET confirmed
automatic push scanning and the weekly schedule are inactive. Repository
workflows remain manual-only; do not re-enable automatic CodeQL without
resolving that policy.

## Campaign approval record

Every manual campaign should identify:

- openi2pd commit SHA and Java `i2p-2.14.1` peeled commit.
- Affected components and the static proposals or changes under test.
- Workflow file, including ref, and every non-default input.
- Platforms, compilers, cryptographic providers, Android ABI/API and
  packaging targets.
- Required tests, sanitizers, fuzzing, mixed-router or device lanes.
- Required artifacts, log retention and diagnostic collection rules.
- Acceptance criteria and known capability skips.
- The supervisor who approved the run and the run ID returned by GitHub.

## Workflow constraints

Validation workflows remain `workflow_dispatch` entry points. Do not add
automatic triggers, `secrets: inherit`, `continue-on-error` for mandatory
jobs, source-built OpenSSL downloads, unpublished package publication,
or self-approval hooks. Jobs that only sign or publish an already
validated artifact remain isolated from checkout and compilation.

## Honest status vocabulary

Static implementation and prepared tests are not dynamic validation.
Use `Implemented / static`, `Pending CI compilation`, `Pending CI tests`,
`Awaiting supervisor approval`, `CI pending`, `CI failed` and
`Validated by CI` only for the scope actually evidenced. Include the
exact run ID, job name, commit SHA and artifact digest when recording a
passed validation.

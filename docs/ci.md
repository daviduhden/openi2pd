<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Continuous integration

Read the [approval prerequisites for all manual workflows](ci/SUPERVISOR-APPROVAL.md).
The [validation matrix](ci/VALIDATION-MATRIX.md) maps jobs to platforms.
Entry workflows run manually. Select the intended revision and record
the full commit, inputs and job identifiers with the results.

- Linux jobs cover install components, interoperability and separate
  OpenSSL branches. OpenBSD exercises LibreSSL. Windows uses native jobs.
- Android builds and device tests have separate requirements. Signing
  uses a protected environment isolated from build steps.
- `validation.yml` covers source documentation, static contracts,
  sanitizers and fuzzing. `security.yml` covers dependency review and
  software inventory. Check the applicable inputs before comparing runs.
- Package installation, upgrades and release bundles require separate
  evidence. See [maintenance](maintainers/README.md).

Inspect warnings even in successful jobs. Download the matching reports,
identify skipped checks and follow the [regression guide](BUILD-REGRESSIONS.md).

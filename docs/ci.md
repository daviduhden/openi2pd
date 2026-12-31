<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Continuous integration

All build and test entry workflows are manual (`workflow_dispatch`); reusable
workflows are called only from those manual entries. Maintainers select the
intended revision, record the full commit, inputs and job identifiers, and
inspect results on that exact revision. See
[continuous integration procedures](maintainers/continuous-integration.md) for
the workflow inventory, dispatch examples and evidence rules.

- Linux jobs cover install components, interoperability and separate
  OpenSSL branches. OpenBSD exercises LibreSSL. Windows uses native jobs.
- Android builds and device tests have separate requirements. Signing uses a
  protected environment isolated from build steps.
- `validation.yml` covers source documentation, static contracts, sanitizers
  and fuzzing. `security.yml` covers dependency review and software inventory.
  Check the applicable inputs before comparing runs.
- Package installation, upgrades and release bundles require separate
  evidence. See the [release process](maintainers/release-process.md) and
  [reproducible builds](maintainers/reproducible-builds.md).

Inspect warnings even in successful jobs. Download the matching reports,
identify skipped checks and follow the [regression guide](testing.md).
A successful job covers only the cases actually run on that commit; cancelled
or skipped required cases are not validation evidence.

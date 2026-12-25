<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: regression history index.
-->

# Regression history

The detailed, append-only regression inventories remain in:

- [BUILD-REGRESSIONS.md](../BUILD-REGRESSIONS.md) for build,
  portability and packaging regressions.
- [COMPILATION-ERRORS.md](COMPILATION-ERRORS.md) for exact-run compile
  and link diagnostics.
- [COMPILATION-WARNINGS.md](COMPILATION-WARNINGS.md) for warning
  families including successful-job diagnostics.
- [COMPILATION-PATTERNS.md](COMPILATION-PATTERNS.md) for recurring
  patterns and preventive contract checks.
- [RUNTIME-ERRORS.md](RUNTIME-ERRORS.md) for runtime, sanitizer and
  loader findings.
- [TEST-FAILURES.md](TEST-FAILURES.md) for executed CTest, Android and
  packaging failures.
- [REGRESSION-PATTERNS.md](REGRESSION-PATTERNS.md) for cross-platform
  root-cause patterns.

## Status vocabulary

Use `HISTORICALLY_CONFIRMED`, `STATICALLY_CONFIRMED`,
`STATICALLY_CORRECTED`, `SUSPECTED`, `TEST_PREPARED`,
`AWAITING_SUPERVISOR_APPROVAL`, `PREVIOUSLY_VALIDATED` and
`REVALIDATION_REQUIRED` explicitly. Earlier passing runs on a revision
are `PREVIOUSLY_VALIDATED`; later edits require
`REVALIDATION_REQUIRED` until a fresh manual run passes.

## Current follow-up rule

When a new static change corrects a defect, append the exact code path,
equivalent-pattern search, prepared regression and pending validation
entry to the owning inventory. Do not close a finding merely because
the original diagnostic disappeared. A correction is statically
complete only after consumers, tests, documentation and tracking are
synchronized; dynamic validation remains a supervisor-approved manual
CI decision.

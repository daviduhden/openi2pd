<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: regression history index.
-->

# Regression history

The detailed, append-only regression inventories remain in:

- [BUILD-REGRESSIONS.md](../build-regressions/BUILD-REGRESSIONS.md) for build,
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
Current worktree additions from the December 25e static batch are
included in every lane's pending scope: protocol v8 storage listing/private
selectors, Sybil persistence/config/artifact tests, LeaseSet receipt/cache
regressions, blind-cache codec/marker tests, torrent V3/web-seed/Android
SAF v2/JNI paths, Android conflict and identity visual UI, and TUI
RandomArt.

December 26 static additions are also pending in every lane: upstream
ratchet/RouterInfo tests, Windows monitor/capability tests, Android JNI
role matrix and brokerized SAF v5 creation/device tests, mail POP3/MIME,
I2CP legacy selection, NetDb pending LeaseSet lookups, BlindCache
kind 17/class 24 persistence, SSU2 keepalive, torrent layered budgets,
ordered tracker/DHT propagation, AIMD pipeline, expanded packaging
inventory/checkers and Android/Windows host contracts. The I2PTunnel/proxy
continuation adds token-owned streaming acceptors, per-section proxy auth
isolation, SOCKS `ipmapping`, Java aliases, asynchronous SOCKS handoff and
the prepared Java/native tunnel-proxy matrix; all remain Pending CI. New
Gentoo/Nix/Guix host validation and Windows installer/upgrade checks have no
automated lane and need separate host validation.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: agent security review checklist.
-->

# Security review checklist

Use this read-only checklist for each implementation group before
integration; record found defects, fixes and remaining risk in tracking.

1. **Authority**: Does the change remove, preserve or add capability?
   Any process with external network plus general persistent writes must
   be labelled legacy, not isolated.
2. **Policy installation**: Is every mandatory OS sandbox/probe fail-closed?
   Is there any fallback to an unsandboxed or weaker-token process?
3. **IPC**: Shared registry role/direction/descriptor policy, exact frame
   bounds, peer identity, generation fencing, cancellation and shutdown
   order are still enforced; no generic path/shell/config operation added.
4. **Memory/concurrency**: Ownership/lifetimes, exception paths, stale
   callbacks, timers/resolvers/socket operations, secret cleansing, size
   arithmetic and platform width/alignment guards.
5. **Privacy**: No new telemetry, clearnet/DNS fallback, secret/path log
   (use `LogPathLabel`), clearnet numeric-spelling bypass, clipboard/backup/
   notification leakage or unminimized metadata; status surfaces are
   read-only, non-secret and do not overclaim sandbox/worker health.
6. **Compatibility**: Wire/persisted formats and Java 2.14.1 behavior are
   unchanged unless explicitly documented and tested; optional features
   remain opt-in and platform guards preserve other OSes.
7. **Tests/docs**: Focused regressions/static guards prepared in the owning
   test files and CMake registration checked; human docs, `.agents/security`,
   skills and pending validation rows synchronized.
8. **Evidence**: Never label source review as build/runtime validation.

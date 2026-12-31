<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity coverage.
-->

# Functional parity coverage

Coverage is computed from the structured register, not from estimates
or file counts. The current register (December 31, 2026 reconciliation)
contains:

| Dimension | Value |
|---|---:|
| Feature rows (`FEAT-####`) | 153 |
| Category: app | 72 |
| Category: core | 31 |
| Category: router | 29 |
| Category: config | 11 |
| Category: distribution | 7 |
| Category: platform | 3 |
| Feature status PARTIAL | 65 |
| Feature status IMPLEMENTED | 45 |
| Feature status ARCHITECTURE_SPECIFIC | 25 |
| Feature status EQUIVALENT | 6 |
| Feature status DIFFERENT | 4 |
| Feature status DISCOVERED | 4 |
| Feature status NOT_EVALUATED | 2 |
| Feature status MISSING | 1 |
| Feature status EXPERIMENTAL | 1 |
| Unique proposal IDs | 264 |
| Proposal batch rows | 385 |
| Proposal batches | 19 |
| Latest proposal status PARTIAL | 159 |
| Latest proposal status IMPLEMENTED | 98 |
| Latest proposal status DISCOVERED | 7 |
| Prepared/executed test rows (`TEST-####`) | 88 |

The proposal batch counts include 19 batches from `initial-2026-10-20`
through `static-2026-12-30`; see `data/proposals.tsv` for the authoritative
append-only rows. `data/regressions.tsv` retains historical rows through
REG-0043 only: later registered regressions (REG-0435 through REG-0513)
live in [BUILD-REGRESSIONS](../build-regressions/BUILD-REGRESSIONS.md)
markdown and were not fabricated into the TSV. Proposal status bookkeeping
is not implementation validation.

## Status definitions for equivalence

A feature is `EQUIVALENT` only when Java behavior is understood, a real
native implementation is integrated and reachable through its proper
surface, errors and persistence are handled, security invariants are
preserved, adequate tests exist and required dynamic validation passed.
`SUPERIOR` additionally requires a demonstrated advantage.

Do not count:

- a stub, unused class or unconnected interface as implemented;
- a partial implementation as complete;
- a successful build as functional verification;
- a unit test alone as live Java interoperability;
- an architecture-specific Java facility as a missing user capability.

## Interim counters

The inventory intentionally does not publish a single "percent
equivalent" number while 159 proposals remain partial and manual CI for
the current dirty worktree remains pending. Counters here are static
register bookkeeping only; no row counts as dynamically validated until
its manual CI evidence is linked from `validation.md`. The per-category
table can be regenerated from `data/features.tsv` and updated only with
verifiable evidence. Existing CI run `52887020976` on `ccf8b97d2` is
failure evidence only (Snark static helper dereference and
`test-i2pcontrol-credential.cpp:128` const `X509_NAME` compile, both
fixed uncommitted in the current dirty descendant).

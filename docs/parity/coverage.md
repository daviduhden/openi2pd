<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity coverage.
-->

# Functional parity coverage

Coverage is computed from the structured register, not from estimates
or file counts. The current register contains:

| Dimension | Value |
|---|---:|
| Feature rows (`FEAT-####`) | 138 |
| Category: app | 63 |
| Category: core | 29 |
| Category: router | 26 |
| Category: config | 11 |
| Category: distribution | 6 |
| Category: platform | 3 |
| Unique proposal IDs | 250 |
| Proposal batch rows | 335 |
| Latest status PARTIAL | 155 |
| Latest status IMPLEMENTED | 78 |
| Latest status DISCOVERED | 17 |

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
equivalent" number while 155 proposals remain partial and manual CI for
the current worktree remains pending. Counters here are static register
bookkeeping only; no row counts as dynamically validated until its
manual CI evidence is linked from `validation.md`. The per-category
table can be regenerated from `data/features.tsv` and updated only with
verifiable evidence.

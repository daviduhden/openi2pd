<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity proposals.
-->

# Proposal register

Proposals are stored append-only in
[`data/proposals.tsv`](data/proposals.tsv). The register contains 251
unique proposal identifiers across 348 batch rows: the legacy
`initial-2026-10-20` (92), `followup-2026-12-21` (120),
`native-2026-12-21` (20), `new-2026-12-23` (16),
`native-2026-12-24` (1), `new-2026-12-24` (28),
`static-2026-12-24` (22), `parity-2026-12-24` (16),
`static-2026-12-25` (20), `static-2026-12-25b` (4),
`static-2026-12-25c` (2) and `static-2026-12-25d` (7) batches.

The latest status per identifier after the static 2026-12-25d batch is:

| Status | Proposals |
|---|---:|
| PARTIAL | 160 |
| IMPLEMENTED | 82 |
| DISCOVERED | 9 |

Priorities cover P0 (15), P1 (107), P2 (95) and P3 (34). All
`IMPLEMENTED` rows remain `STATICALLY_REVIEWED` only; none is promoted
to `VALIDATED` until the corresponding manual CI evidence passes.

## Automatic approval

The owner has approved all technically justified proposals required for
functional parity with stable Java 2.14.1. Approval does not mark work
implemented: a proposal becomes `IMPLEMENTED` only after code, consumer
integration, tests and documentation are in place, and `VALIDATED` only
after its required manual CI evidence passes.

## Proposal record

Every new proposal records: identifier, name, description, Java
equivalent and exact references, current openi2pd references, observed
difference, expected outcome, design, affected components, interface/IPC/
TUI/Android impact, dependencies, complexity, risks, privacy, tests,
acceptance criteria, priority, status, commits and CI evidence.

The compact TSV row keeps the searchable essentials; detailed rationale
for a batch may live in linked Markdown or commit messages. Do not
rewrite historical rows: append a new batch row for status transitions
when a proposal is implemented or validated.

## Priority

- P0: build/runtime crash, data loss, interoperability regression,
  isolation failure or serious stability defect.
- P1: router/transports/protocols/tunnels/netDb/client services/
  persistence/privilege separation.
- P2: I2PSnark, I2PTunnel, address book, integrated services and
  administration.
- P3: TUI/Android/CLI experience, accessibility, localization.
- P4: performance, refactoring, tooling, packaging, documentation.
- P5: future extensions and experimental work.

Stable features are not excluded because they are complex, web-based in
Java, need a separate process or need new tests. Actual security or
architecture conflicts are recorded as justified exceptions.

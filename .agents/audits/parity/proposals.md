<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity proposals.
-->

# Proposal register

Proposals are stored append-only in
[`data/proposals.tsv`](data/proposals.tsv). Reconcile status by identifier
in batch order. Later entries can update an existing proposal.

## Recent deltas

PROP-2082 follows `RatchetSKM.OutboundSession.getReverseSendKey` at
`i2p-2.14.1`. The Java count starts at zero and the guard rejects only
counts over 128. A native pending set keeps the same retry allowance.
An unsuccessful wrap never spends an attempt. A final authenticated
tag can arrive after the announcements stop. This change has no impact
on the IPC schema, UI or wire encoding. Preserve the timeout, duplicate
checks and promotion rules. Follow CONC-4506 and RT-201 for the
failure and reordering cases. The new row has no build or runtime
evidence. The preceding December 26 batches include PROP-2081.

## Historical snapshot through December 25 (not current; retained for history)

The summary below predates the December 26 and subsequent entries and is
kept as a labeled historical snapshot only. The current register (December
31, 2026) has 385 batch rows, 264 unique proposal IDs and 19 batches, with
latest status PARTIAL 159, IMPLEMENTED 98 and DISCOVERED 7. The historical
register listed 251 unique proposal identifiers in the
`initial-2026-10-20` (92), `followup-2026-12-21` (120),
`native-2026-12-21` (20), `new-2026-12-23` (16),
`native-2026-12-24` (1), `new-2026-12-24` (28),
`static-2026-12-24` (22), `parity-2026-12-24` (16),
`static-2026-12-25` (20), `static-2026-12-25b` (4),
`static-2026-12-25c` (2) and `static-2026-12-25d` (7) batches.

Historical status by identifier after the static 2026-12-25d batch (not
current; current values are PARTIAL 159, IMPLEMENTED 98, DISCOVERED 7):

| Status | Proposals |
|---|---:|
| PARTIAL | 160 |
| IMPLEMENTED | 82 |
| DISCOVERED | 9 |

Historical priorities covered P0 (15), P1 (107), P2 (95) and P3 (34); the
current reconciliation has P0 15, P1 109, P2 103 and P3 37. All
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

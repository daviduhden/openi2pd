<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity inventory.
-->

# Feature inventory

The authoritative per-feature inventory is
[`data/features.tsv`](data/features.tsv). Each row contains a permanent
`FEAT-####` identifier, category, module, feature name, Java source
evidence, observed Java behavior, openi2pd surface, status, validation
state, linked legacy IDs and notes.

## Current snapshot

The register (December 31, 2026 reconciliation) records 153 feature rows
across these categories:

| Category | Rows |
|---|---:|
| app | 72 |
| core | 31 |
| router | 29 |
| config | 11 |
| distribution | 7 |
| platform | 3 |

Latest status distribution (static reconciliation; all current dirty
implementation rows remain Pending CI compilation and Pending CI tests):

| Status | Rows |
|---|---:|
| PARTIAL | 65 |
| IMPLEMENTED | 45 |
| ARCHITECTURE_SPECIFIC | 25 |
| EQUIVALENT | 6 |
| DIFFERENT | 4 |
| DISCOVERED | 4 |
| NOT_EVALUATED | 2 |
| MISSING | 1 |
| EXPERIMENTAL | 1 |

The companion proposal register has 385 batch rows (264 unique proposal
IDs, 19 batches; latest status PARTIAL 159, IMPLEMENTED 98, DISCOVERED 7)
and 88 test rows. These counts are inventory bookkeeping, not a validated
equivalence percentage. Rows with `STATICALLY_REVIEWED` validation may
still be `PARTIAL` or need manual CI; rows marked `EQUIVALENT` still
require current-revision dynamic evidence before a final equivalence
claim. Historical `data/regressions.tsv` rows stop at REG-0043; markdown
[BUILD-REGRESSIONS](../build-regressions/BUILD-REGRESSIONS.md) holds
REG-0435 through REG-0513 and was not fabricated into TSV.

## Discovery scope

The inventory covers core Java data, crypto, naming, datagram and client
APIs; router lifecycle, transports, netDb, tunnel pools/build, I2NP,
garlic and peer management; configuration; applications and services
including I2PSnark, I2PTunnel, address book, SusiDNS, SusiMail,
I2PControl, proxies, console administration and update/plugin surfaces;
and platform/packaging/test metadata. Java-only infrastructure is
classified in `exceptions.md`.

## Maintenance

Add a feature row when an audit identifies a distinct observable
capability or a deliberate architecture-specific difference. Link
implementation proposals in `existing_ids` and keep `notes` specific
enough for another agent to resume without conversation history.

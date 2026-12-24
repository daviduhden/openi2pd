<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity dependencies.
-->

# Dependencies and integration order

The `integrate_after` column of `data/proposals.tsv` records ordering
between proposals. Dependencies are intentionally coarse: shared
interfaces (`TuiProtocol.h`, `privsep/Protocol.h`, `RouterContext`,
`ClientContext`, `TorrentsState`, CMake and tests) require coordinator
review before integration.

## Dependency clusters

| Cluster | Prerequisites | Enabled work |
|---|---|---|
| I2CP delivery and multiplexing | PROP-101 | deferred delivery, multiplexed sessions, auth/TLS listeners, reverse blind-data cache (`PROP-2005`; client Meta resolution is not a Java gap) |
| SAM authentication and subsessions | PROP-103 | TLS listeners, protocol-aware RAW/datagram dispatch and receiver limits |
| Addressing and naming | PROP-110, PROP-111 | signed subscription updates, multi-destination names, b33/blinding naming |
| Tunnel capacity | PROP-006, PROP-007 | cross-destination build coordination, pool policy and peer diversity |
| Torrent transfer policy | PROP-202 | upload slots, endgame, sequential download, bandwidth and queue policy |
| Administration data | PROP-401, PROP-405 | rate queries, typed configuration, tunnel pool operations and diagnostics |
| Delegated storage | PROP-504, PROP-407 | encrypted credentials, role authorization and persistence boundaries |
| Identity/key operations | PROP-301 | fallible signing, hybrid transcripts, RSA identities and credential management |

## Integration rules

1. Do not land a dependent change before its prerequisite's interface
   and invariants are reviewable.
2. Shared protocol versions and message types change in one commit with
   their encoder, decoder, worker allowlist and negative tests.
3. A feature is not complete until its daemon backend, TUI/Android/CLI
   consumers and documentation agree on the closed operation set.
4. Persisted-format changes need explicit format versioning, migration
   and rollback notes.
5. Manual workflows run after coherent published groups; in-progress work
   continues on independent proposals while CI runs.

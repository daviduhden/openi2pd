<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperability program index.
-->

# Interoperability program

This directory is the topic-oriented index for bidirectional
interoperability with stable I2P Java. The detailed static audit and
historical evidence remain in
[INTEROPERABILITY.md](../INTEROPERABILITY.md); the feature and proposal
registers live in [docs/parity](../parity/README.md).

## Reference and rules

- Stable comparison target: I2P Java `2.14.1`, peeled commit
  `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` (network ID 2, wire/API
  version `0.9.71`).
- Every contract is reviewed in both directions: Java producer to
  native consumer and native producer to Java consumer.
- Static source alignment is not demonstrated interoperability. Live
  differential evidence requires supervisor-approved manual CI.
- No Java desktop runtime, web console or non-I2P fallback may be
  introduced for interoperability.

## Pages

| Area | Document |
|---|---|
| Reference and provenance | [reference.md](reference.md) |
| Protocol overview | [protocols.md](protocols.md) |
| Transports | [transports.md](transports.md) |
| Wire messages | [messages.md](messages.md) |
| Identities and keys | [identities.md](identities.md) |
| netDb | [netdb.md](netdb.md) |
| Tunnels | [tunnels.md](tunnels.md) |
| Client protocols | [clients.md](clients.md) |
| Router applications | [applications.md](applications.md) |
| I2PSnark | [torrents.md](torrents.md) |
| Formats and persistence | [formats.md](formats.md) |
| Version matrix | [versions.md](versions.md) |
| Platforms | [platforms.md](platforms.md) |
| Differential test matrix | [test-matrix.md](test-matrix.md) |
| Known differences | [known-differences.md](known-differences.md) |
| Validation status | [validation.md](validation.md) |

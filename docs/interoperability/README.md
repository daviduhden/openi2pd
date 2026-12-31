<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperability program index.
-->

# Interoperability with I2P Java

Start with the [protocol matrix](protocols.md) to identify the interface
a client or router uses. For example, a successful SAM negotiation proves
that the local bridge understands a command. A cross-router stream also
depends on destination lookup, tunnels, and remote delivery.

The [reference](reference.md) identifies the Java code used for comparison.
The [test matrix](test-matrix.md) separates byte-level comparisons from
live transfers. See the [compatibility overview](../compatibility/interoperability.md)
for release scope.

| Question | Read |
|---|---|
| Can my application connect? | [Client protocols](clients.md), [applications](applications.md), [I2PSnark](torrents.md) |
| How do routers exchange messages? | [Transports](transports.md), [I2NP](messages.md), [tunnels](tunnels.md) |
| How are destinations identified and found? | [Identities](identities.md), [netDb](netdb.md) |
| Can I reuse existing data? | [Formats](formats.md), [known differences](known-differences.md) |
| Which versions and environments matter? | [Versions](versions.md), [platforms](platforms.md), [validation](validation.md) |

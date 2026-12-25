<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperability protocols.
-->

# Protocols

| Contract | Direction reviewed | Specification / Java evidence | Native status |
|---|---|---|---|
| NTCP2 | Java<->native handshake and data phase | Proposal 111; Java `NTCP2Transport` | Implemented / static, residuals in `NET-172` |
| SSU2 | Java<->native handshake, relay, PeerTest, fragments | Proposal 111; Java `SSU2Transport` | Implemented / static, residuals tracked |
| I2NP | Both producers and consumers | I2NP message table; Java 2.14.1 wire `0.9.71` | Implemented / static |
| Garlic / tunnels | Both directions | Proposal 123/tunnel build records | Implemented / static; core-only keys |
| netDb | Store, lookup, search reply, floodfill | Java Kademlia/NetDb jobs | Implemented / static; receipt/sub-DB residuals |
| SAM | Client command/reply and stream/datagram | Java SAM v3 handlers | Implemented / static |
| I2CP | Client messages and status codes | Java client protocol tables | Implemented / static |
| Streaming | Both directions, reset, limits | Java ConnectionManager/Connection | Implemented / static |
| Datagram1/2/3/RAW | Wire and SAM defaults | Java datagram classes | Implemented / static |
| I2PTunnel/proxies | HTTP, SOCKS, IRC, Streamr | Java I2PTunnel handlers | Implemented / static; live validation pending |
| Address book / reseed | Formats, trust and updates | Java addressbook/reseed | Implemented / static; TLS stricter than Java |
| I2PControl | Management JSON | Java I2PControl | Implemented / static; hashed credential native format |
| I2PSnark | BitTorrent over I2P | Java I2PSnark/BEPs | Implemented / static; durable magnet/endgame residual |

Every row requires bidirectional static review and a prepared
differential scenario before it can be called interoperable. See
[test-matrix.md](test-matrix.md) and
[The detailed audit](../INTEROPERABILITY.md).

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: interoperability protocols.
-->

# Protocol support and limits

The table describes code paths in the OpenI2Pd 4.3.0 release and the
unchanged 4.3.1 maintenance candidate.
Each row names a separate question for a mixed network. See the
[wire specifications](../protocols/README.md) and [validation status](validation.md).

| Interface | Native implementation | What to check with Java |
|---|---|---|
| [NTCP2](transports.md) | TCP handshake, padding negotiation, encrypted frames | Swap initiator and responder and compare negotiated options |
| [SSU2](transports.md) | UDP sessions, relay, peer tests, fragments and acknowledgments | Exercise loss, retransmission and both address families |
| [I2NP](messages.md) | Full and compact headers, database and delivery messages | Compare parsing and expiration across header conversions |
| [Garlic and tunnels](tunnels.md) | Clove processing, build records, renewal | Switch gateway and endpoint roles and replace tunnels under load |
| [netDb](netdb.md) | Store, lookup, search replies and floodfill handling | Distinguish replies from publications in both stores |
| [SAM and I2CP](clients.md) | Local bridge and binary client protocol | Connect the same client to both routers and compare replies |
| [Streaming and datagrams](clients.md) | Streams, Datagram1/2/3 and RAW | Exchange payloads, ports and protocol identifiers in each direction |
| [I2PTunnel and proxies](clients.md) | HTTP, SOCKS, IRC and Streamr handlers | Verify delivery to the intended service, reserved `proxy.i2p` local replies, single-label clearnet refusal, b32 status thresholds, supercookie stripping and rejection of disallowed targets |
| [Address book and reseed](applications.md) | Subscription and signed bootstrap formats | Check trust stores and stricter HTTPS handling |
| [I2PControl](applications.md) | JSON management requests | Compare errors and metrics separately from password storage |
| [I2PSnark](torrents.md) | I2P peer, metadata and tracker messages | Swap seeder and downloader, including private torrents |

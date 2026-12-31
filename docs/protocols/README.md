<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Protocol documentation

The I2P project maintains the following wire specifications.

- [I2P specifications](https://i2p.net/en/docs/specs/)
- [Common structures](https://i2p.net/en/docs/specs/common-structures/)
- [I2NP](https://i2p.net/en/docs/specs/i2np/)
- [NTCP2](https://i2p.net/en/docs/specs/ntcp2/)
- [SSU2](https://i2p.net/en/docs/specs/ssu2/)
- [Tunnel creation](https://i2p.net/en/docs/specs/tunnel-creation/)
- [Tunnel message](https://i2p.net/en/docs/specs/tunnel-message/)
- [ECIES-X25519-AEAD-Ratchet](https://i2p.net/en/docs/specs/ecies/)
- [Streaming](https://i2p.net/en/docs/specs/streaming/)
- [Datagrams](https://i2p.net/en/docs/specs/datagrams/)
- [SAM](https://i2p.net/en/docs/specs/samv3/)
- [I2CP](https://i2p.net/en/docs/specs/i2cp/)
- [SU3](https://i2p.net/en/docs/specs/su3/)

## Following a message through openi2pd

1. An application uses [SAM or I2CP](../interoperability/clients.md) to
   reach its local router. Streaming and datagrams carry application data.
2. The router uses [netDb](../interoperability/netdb.md) to find a
   destination's published LeaseSet and its inbound tunnel gateways.
3. [I2NP messages](../interoperability/messages.md) carry payloads and
   routing instructions. [Tunnels](../interoperability/tunnels.md)
   separate application endpoints from intermediate routers.
4. Adjacent routers exchange frames over [NTCP2 or SSU2](../interoperability/transports.md).

Consult the [Java compatibility matrix](../interoperability/protocols.md)
and the compact [Java compatibility summary](../compatibility/java-i2p.md)
for implementation boundaries. [Terminal administration](../tui-ipc.md)
uses a separate local protocol.

## Supported versions and native limits

These values describe the current source implementation; the detailed
compatibility pages explain what still requires mixed-network validation.

| Interface | Native support | Selected native limits and notes |
|---|---|---|
| NTCP2 / SSU2 | TCP and UDP router transports with hybrid post-quantum negotiation when the provider supports it | Per-source handshake admission and padding options are bounded; provider capability controls advertised options |
| I2NP, tunnels, netDb | Full/compact headers, database store/lookup, tunnel build and transit processing | Bounded clove policy; `DatabaseLookup` reply key `0x12` is structurally parsed as parse-only but fails closed with no encrypted reply because the derived KDF is absent |
| SAM | Versions 3.0-3.3 negotiated over `HELLO VERSION` | Up to 64 control connections, 64 pending forwards, 50 queued accepts; SAM `RAW SEND` max 32768 bytes, `DATAGRAM SEND` max 31744 bytes |
| I2CP | Session control, HostLookup, BlindingInfo, LeaseSet signing and messages | Message ceiling 65535 bytes; bounded send/receive queues and destination/session limits |
| BOB | Legacy bridge with i2pd command extensions | Enable explicitly (`bob.enabled`); prefer SAM for new clients |
| I2PControl | JSON-RPC over HTTP/TLS or a local socket | HTTP request body up to 65,536 bytes; one decimal `Content-Length`; no `Transfer-Encoding`; bounded connections/tokens |
| Streaming / datagrams | Streaming plus Datagram1, Datagram2, Datagram3 and RAW | Streaming retransmission/close/reset; per-peer datagram queues are bounded; RAW payloads are untrusted |
| SU3 / reseed | Signed update and bootstrap archives | DSA-SHA1 (where provider policy permits), RSA, ECDSA and Ed25519/RedDSA signature verification and TLS/redirect policy apply before trust |
| Torrents | BEP 3/9/10/12/15/19 over I2P, DHT/PEX, tracker tiers and comments | I2P-only peers/trackers; bounded metadata, tables, request deadlines and state |

[API references](../devs/api/index.md) describe each local integration
surface. The [developer guide](../developer-guide/README.md) maps tasks to
starting points.

## Choose the right compatibility check

| Observation | What to check next |
|---|---|
| A local client receives a SAM greeting | Check the negotiated version, session style and listen port in the [client reference](../interoperability/clients.md). Verify session creation separately. |
| A destination resolves but a connection stalls | Inspect the [LeaseSet and lookup rules](../interoperability/netdb.md), lease expiry, tunnel construction and delivery to the intended port. |
| A peer accepts a transport handshake | Exchange application bytes in both directions. Reconnect and verify fresh session state before attributing a failure to an application. |
| Java and native parsers accept a fixture | Record the fixture revision. Repeat with independent live endpoints in the [isolated test matrix](../interoperability/test-matrix.md). |

Use the [Java revision and known differences](../compatibility/interoperability.md)
when choosing test identities. Check the [release results](../maintainers/continuous-integration.md)
for the exact scenarios exercised. In a negative case, the expected
refusal counts toward policy coverage, not successful data transfers.

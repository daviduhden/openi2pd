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
for implementation boundaries. [Terminal administration](../tui-ipc.md)
uses a separate local protocol.

## Choose the right compatibility check

| Observation | What to check next |
|---|---|
| A local client receives a SAM greeting | Check the negotiated version, session style and listen port in the [client reference](../interoperability/clients.md). Verify session creation separately. |
| A destination resolves but a connection stalls | Inspect the [LeaseSet and lookup rules](../interoperability/netdb.md), lease expiry, tunnel construction and delivery to the intended port. |
| A peer accepts a transport handshake | Exchange application bytes in both directions. Reconnect and verify fresh session state before attributing a failure to an application. |
| Java and native parsers accept a fixture | Record the fixture revision. Repeat with independent live endpoints in the [isolated test matrix](../interoperability/test-matrix.md). |

Use the [Java revision and known differences](../INTEROPERABILITY.md)
when choosing test identities. Check the [release results](../ci/VALIDATION-MATRIX.md)
for the exact scenarios exercised. In a negative case, the expected
refusal counts toward policy coverage, not successful data transfers.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperability test matrix.
-->

# Differential test matrix

| Participants | Scope | Evidence to look for |
|---|---|---|
| Native parser and checked-in fixtures | Serialized structures and invalid input | Per-vector results and the fixture source revision |
| Native peers | Internal behavior | Native test results, including error paths |
| Java and native identity tools | Signing and verification in each direction | Accepted original and rejected tampered data for each key type |
| Java and native routers | Isolated loopback exchange on network ID 42 | Received application data from each sender |
| Java and native SAM bridges | Eight independent HELLO cases per listener | Version selection and refusal tokens |
| SAM 3.2 clients | Four stream pairs | Peer and port headers, exact binary content and end of stream in each direction |
| Java and native tunnel endpoints | HTTP, SOCKS and TCP services | Six transfers, twelve expected refusals and final completion |

The [mixed router harness](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/mixed-router-exchange.sh)
and [tunnel and proxy harness](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/tunnel-proxy-exchange.sh)
use synthetic peers. The Linux workflow exposes `java_mixed_interop`.
Keep results separate for each OpenSSL major. A destination readiness
message allows the peer to start. The proxy harness emits `TUNNEL_PROXY_OK`
after the transfer and refusal checks.

### Connection roles

| Connector | Acceptor | Source port | Destination port |
|---|---|---:|---:|
| Java | openi2pd | 31001 | 41001 |
| openi2pd | Java | 31002 | 41002 |
| Java | Java | 31003 | 41003 |
| openi2pd | openi2pd | 31004 | 41004 |

These are SAM stream ports. The I2CP payload exchange uses 1234 and
2345 in opposite directions. Each SAM direction carries 11 bytes
sent with the command and 66,048 more bytes. A stream passes only
with all 66,059 bytes and exact EOF. The fixture checks the signed
RouterInfo files again after both writers stop. Keep the four stream
reports separate from tunnel and proxy checks. In particular, the
Java 2.14.1 SOCKS5 refusal path sends reply 2 followed by reply 4
for the three synthetic negative targets. The native proxy sends
one refusal. Compare the full expected sequence for each implementation.

These cases leave separate questions about Java-only baseline behavior,
floodfill role reversal, multi-hop renewal, mobile services and I2PSnark
metadata, comments and piece transfer. See the [fixture inventory](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/README.md)
and [interpretation guide](validation.md).

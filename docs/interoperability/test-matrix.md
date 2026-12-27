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
| Java and native tunnel endpoints | HTTP, SOCKS and TCP services | Six transfers, twelve expected refusals and final completion |

The [mixed router harness](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/mixed-router-exchange.sh)
and [tunnel and proxy harness](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/tunnel-proxy-exchange.sh)
use synthetic peers. The Linux workflow exposes `java_mixed_interop`.
Keep results separate for each OpenSSL major. A destination readiness
message allows the peer to start. The proxy harness emits `TUNNEL_PROXY_OK`
after the transfer and refusal checks.

These cases leave separate questions about Java-only baseline behavior,
floodfill role reversal, multi-hop renewal, mobile services and I2PSnark
metadata, comments and piece transfer. See the [fixture inventory](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/README.md)
and [interpretation guide](validation.md).

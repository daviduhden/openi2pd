<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Communicating with I2P Java

See [version boundaries](interoperability/versions.md) and the [current review](parity/inventory.md) for SAM bounds, discovery paths and destination policy.

Separate the [proxy association](interoperability/transports.md) from
the Java peer's SSU2 session. For [floodfill requests](interoperability/netdb.md)
record the request envelope, reply path and actual response on each leg.

| Java reference | Revision |
|---|---|
| Current target tag | `i2p-2.14.1` |
| Target commit (peeled tag) | `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` |
| Tag object | `1e85daffd1d5ab4add91a0fc7af30525dcca2808` |

The table describes source support. A client connecting to both routers
can still encounter different reply codes or timeout behavior. No row
implies a successful two-way transfer on the development revision.
Current source corrections from the December 30 static pass are recorded in
[BUILD-REGRESSIONS](BUILD-REGRESSIONS.md) and
[pending validations](ci/PENDING-VALIDATIONS.md); notably direct-garlic
netDb sender binding and non-floodfill go-away replies still require
isolated Java comparisons.

| Protocol | Native behavior | What to verify with Java |
|---|---|---|
| NTCP2 and SSU2 | Session establishment and encrypted transport | Swap initiator and responder, transfer payloads, exercise reconnect and packet loss. Repeat SSU2 traffic after restarting the native service with pending timers. |
| I2NP and tunnels | Message delivery, forwarding and tunnel builds | Check expiry, renewal and delivery through mixed hops. |
| netDb | RouterInfo and LeaseSet publication and lookup | Resolve from a cold cache, then refresh. Check complete gzip output in direct and SSU2 RouterInfo delivery. Meta entries do not provide ordinary client delivery. |
| SAM and I2CP | Client sessions and destination lookup | Exercise each session style, result code and port mapping with the same client. |
| I2PControl | Fixed-length HTTP POST requests up to 65,536 body bytes | Compare the same client against both routers. Check byte counts for UTF-8 and record rejection of conflicting framing separately. |
| Streaming and datagrams | Ordered streams and message delivery | Java 2.14.1 Streaming fails to verify a SYN with a type-4 destination identity. Use a type-0 identity for new interoperable tunnels. LeaseSet2 can still use X25519. Check closure, framing, size bounds and sender identity separately. |
| BitTorrent over I2P | Peer transfer and metadata exchange | Exchange synthetic content in each direction and verify the resulting pieces after restart. |

Compare [known differences](interoperability/known-differences.md),
[protocol specifications](protocols/README.md) and the
[test matrix](interoperability/test-matrix.md). Earlier vectors retain
their original source versions. A parser accepting a vector establishes
only that particular decoding result.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Java I2P compatibility

OpenI2Pd compares its wire behavior with the stable Java I2P release
**2.14.1**. The comparison target is identified in source by the tag and
peeled commit, not by a product version alone.

| Identifier | Value |
|---|---|
| Java comparison target | `i2p-2.14.1` |
| Target commit | `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` |
| Annotated tag object | `1e85daffd1d5ab4add91a0fc7af30525dcca2808` |
| Router wire/API version | `0.9.71` |
| Network ID | `2` on the public network; isolated mixed tests use `42` |
| Latest published release | `4.3.1` (isolated mixed exchanges repeated on OpenSSL 3 and 4) |
| Previous published release | `4.3.0` |
| Earlier published release | `4.2.0` |

The authoritative revision pins and comparison rules are in
[the interoperability reference](../interoperability/reference.md) and
[version boundaries](../interoperability/versions.md).

## Supported protocol surface

The following interfaces have native implementations. The table identifies
where the implementation lives and what still requires a mixed-network check
with Java.

| Interface | Native implementation | Java comparison focus |
|---|---|---|
| NTCP2 | TCP handshake, padding negotiation and encrypted frames | Swap initiator and responder; compare negotiated options and RouterInfo advertisements |
| SSU2 | UDP sessions, fragments, ACKs, relay, peer test and hole punch | Loss, reorder, reconnection, both address families and proxy/relay paths |
| I2NP | Full and compact headers, database, tunnel and delivery messages | Header conversion, expiry, checksum and clove policy |
| netDb | RouterInfo, LeaseSet/LeaseSet2, encrypted/meta LeaseSet handling, floodfill store and lookup | Store replies, lookup routing, exploration, referrals and token handling |
| Tunnels and garlic | Build records, transit processing, gateway/endpoint handling, ECIES/X25519 ratchet | Mixed hops, renewal, delivery status and sender-bound authority |
| SAM | Versions 3.0 through 3.3; stream, datagram, raw and subsession commands | Version negotiation, session styles, `ADD`/`REMOVE`, port headers and data transfer |
| I2CP | Session configuration, HostLookup, BlindingInfo, LeaseSet signing and messages | Session replacement, lease requests and HostLookup/BlindingInfo variants |
| Streaming and datagrams | Streaming, Datagram1/2/3 and RAW | Connection setup, retransmission, sender identity, payload limits and first contact |
| Proxies and service tunnels | HTTP, HTTPS CONNECT, SOCKS4/5, IRC and Streamr handlers | Target selection, reserved `proxy.i2p` local replies, single-label clearnet refusal, outproxy behavior, b32 502/504/400 thresholds, supercookie stripping and refusal paths |
| I2PControl | Local JSON-RPC over HTTP/TLS or a local socket | Errors, metrics and authentication; password storage differs deliberately |
| Address book and reseed | Local names, subscriptions and signed SU3 bootstrap verifying DSA-SHA1 (where provider policy permits), RSA, ECDSA and Ed25519/RedDSA signatures | Trust stores, signature handling and HTTPS policy |
| BitTorrent over I2P | Native I2PSnark-compatible engine, metadata, trackers, DHT and PEX | Seeder/downloader roles, private torrents, metadata exchange and restart |

The detailed per-interface checks are in
[interoperability protocols](../interoperability/protocols.md) and the
[protocol documentation](../protocols/README.md).

## Evidence boundaries

- The checked-in parser fixtures retain historical `i2p-2.13.0` corpus
  provenance. The static validator checks their hashes and Java source
  citations against that reference corpus; it does not re-derive them for
  2.14.1.
- The `i2p-2.14.1` pin is a source comparison target. The 4.3.1 release and
  4.3.0 release on
  `089cd1795` recorded I2CP round trips, Java/native router exchanges and the
  tightened HTTP/SOCKS/tunnel-proxy matrix with OpenSSL 3 and 4 in run
  `53074756065`; no differential parser run against re-derived 2.14.1
  fixtures is recorded.
- Historical `4.2.0` mixed evidence covers only that earlier published
  revision. The 4.3.0 run supersedes its tightened proxy refusal gap but does
  not by itself establish every transport role, reserved `proxy.i2p` reply
  path, b32 status mapping, supercookie-stripping case or long-term renewal;
  see the [4.3.0 release evidence](../releases/4.3.0.md#release-evidence).
- Java 2.14.1 tunnel configuration field and `option.*` aliases are normalized
  statically before tunnel validation (`interface`, `listenPort`, `targetHost`,
  `targetPort`, `targetDestination`, `spoofedHost`, `privKeyFile`,
  `sharedClient`, `proxyList`, proxy auth/outproxy, signature type,
  `leaseSetOption`/`leaseSetClient`, `delayOpen`, `useSSL` and residual
  unmapped options). The parser and instantiation regressions are prepared or
  static only; mixed native/Java configuration migration and runtime behavior
  remain pending validation.
- A parser result establishes behavior for one byte sequence and revision. A
  live exchange establishes only the roles and payloads that completed.

See the [validation guide](../interoperability/validation.md) for the
current pending areas and [known differences](../interoperability/known-differences.md)
for deliberate policy divergences.

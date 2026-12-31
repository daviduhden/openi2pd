<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Interoperability summary

The [interoperability documentation](../interoperability/README.md) describes
how each I2P interface is compared with Java I2P `2.14.1`. This page gives the
compact view and links to the detailed matrices.

| Area | Native coverage | What a mixed test must show |
|---|---|---|
| Transports | NTCP2 over TCP; SSU2 over UDP with fragments, ACKs, relay and peer tests | Both roles, reconnect, loss/reordering and proxy/relay paths |
| I2NP and netDb | Full and compact headers; RouterInfo/LeaseSet publication, lookup and replies | Cold-cache resolution, store acknowledgments, floodfill replies and expiry |
| Tunnels and garlic | Build, transit, gateway/endpoint and clove processing | Mixed hops, tunnel replacement, delivery status and sender-bound routing |
| Client protocols | SAM 3.0-3.3, I2CP, BOB, I2PControl | Same client against both routers, negotiated version, result codes and limits |
| Streaming and datagrams | Streaming, Datagram1/2/3 and RAW | Payloads, ports, protocols, sender identity, closure and malformed input |
| Proxies and tunnels | HTTP, HTTPS CONNECT, SOCKS4/5, IRC and Streamr | Target selection, outproxy policy, refusal paths and no unintended direct connection |
| Torrents | I2PSnark-compatible metadata, peers, trackers, DHT and PEX | Seeder/downloader swap, private swarms, metadata and piece verification after restart |
| Address book and reseed | Local book, subscriptions and SU3 bootstrap | Trust stores, signature checks, redirects and refusal behavior |

## Known differences

Intentional policy differences are recorded in
[known differences](../interoperability/known-differences.md). Examples:

- I2PControl stores a native PBKDF2-HMAC-SHA256 credential record instead of
  Java's bcrypt artifact; legacy plaintext migrates only when the native
  artifact is absent.
- Address-book HTTPS subscriptions verify TLS 1.2+ and enforce bounded
  I2P-only redirects.
- The native administrative interface is the closed TUI/Android/IPC protocol;
  there is no web administration console or desktop JVM requirement.
- Nested garlic messages carried inside a clove are rejected in every clove
  path as a hardening divergence from Java, which queues a nested local
  garlic.
- SAM UDP-forward and BOB hostname resolution are bounded and fail closed;
  `.i2p`/`.i2p.alt` names are refused before DNS.
- Torrent comment deduplication ignores timestamps, wire ages saturate at the
  maximum integer value, and ratings/name ordering remain a presentation
  difference.

## Pending areas

The following areas have static or prepared coverage only and require a
recorded run on the current source with Java `2.14.1`:

- SAM 3.3 session and subsession `ADD`/`REMOVE`, `FORWARD`/`ACCEPT`/`RAW`
  and stream role swaps.
- MetaLeaseSet parsing, storage and cross-type replacement.
- DatabaseLookup reply key `0x12`: Java accepts the wire form; native
  rejects it fail-closed because the proposal-154 derived KDF is not
  implemented. This is a known gap, not a parity result.
- DSRM sender binding, tunnel-build time windows and encrypted build records.
- I2CP HostLookup and BlindingInfo option/authentication variants.
- Datagram2 and Datagram3 minimum, options, offline signature and
  first-contact cases.
- Current-source proxy refusal detail and mixed native/Java key or
  configuration migration.

The detailed status table and reporting rules are in
[interoperability validation](../interoperability/validation.md) and
[differential test matrix](../interoperability/test-matrix.md).

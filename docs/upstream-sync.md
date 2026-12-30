<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Upstream sources and maintenance

openi2pd adapts selected changes from the `openssl` branch of
[PurpleI2P/i2pd](https://github.com/PurpleI2P/i2pd/tree/27b219d8572f67720a93ba56717786ff85773ae9).
The source review through December 29, 2026 ends at
`27b219d8572f67720a93ba56717786ff85773ae9`. This revision identifies
the upstream comparison. For shipped behavior, check the
[release record](releases/4.2.0.md). For exchanges with Java, see the
[reference version](parity/reference.md) and
[interoperability matrix](INTEROPERABILITY.md).

## What changed in the native router

The [October 18–21 review](https://github.com/PurpleI2P/i2pd/compare/872581fae6e195fa3f6530bd4f61bcd9948747cf...9725b8b227293a796c069ac270fa6b5b47cf9a13)
and [later changes](https://github.com/PurpleI2P/i2pd/compare/9725b8b227293a796c069ac270fa6b5b47cf9a13...27b219d8572f67720a93ba56717786ff85773ae9)
affect these development-tree behaviors.

| Area | Effect |
|---|---|
| [Connections](interoperability/transports.md) | SSU2 checks the session state before processing relay, peer-test and path-challenge messages. Router port selection excludes Intel AMT ports 16992–16995. |
| [Reseeding](user-guide/configuration.md) | SU3 verification is mandatory. A configuration that explicitly disables it is rejected. |
| [HTTP proxies and tunnels](user-guide/services.md) | The proxy distinguishes malformed requests (400), oversized headers (431), internal failures (500), gateway errors (502) and timeouts (504). HTTP tunnel headers have a separate 8192-byte limit and reject folded lines. |
| [Network database](interoperability/netdb.md) | Exploration uses an available tunnel pair even for connected peers. Deferred referrals retain the strictest direct-routing permission. Losing the pair after startup cannot switch the lookup to a direct connection. |
| [Stored router information](user-guide/configuration.md) | Startup stops if the router cannot enumerate its cache. Check the data directory and its permissions before restarting. An empty, readable cache can still trigger normal reseeding. |
| [Torrent discovery](user-guide/torrents.md) | A public torrent can register locally when this node is a rendezvous point. Stopping or removing the torrent withdraws that registration. Private torrents stay out of DHT and peer exchange. |
| [Piece selection](torrent/snark-compatibility.md) | In rarest-first mode, the client can continue a piece already in progress with that peer. Among equally rare pieces at the highest eligible priority it favors partial downloads. If storage cannot reserve another piece, an existing lower-priority partial piece can finish and free its slot. |
| [Streaming](https://i2p.net/en/docs/specs/streaming/) | When the first data packet arrives late, buffered later packets prevent the initial handshake timeout from discarding the stream. |

The [terminal](user-guide/terminal-interface.md) and
[Android](user-guide/android.md) provide native administration.
Upstream browser-console assets, legacy makefiles and product versions
stay outside these updates. See the [package matrix](packaging/COMPATIBILITY.md)
for compiler requirements and platform coverage.

## Imported sources

| Project | URL | Branch | Commit | Imported into |
|---|---|---|---|---|
| Documentation | [i2pd_docs_en](https://github.com/PurpleI2P/i2pd_docs_en/tree/30ddc4c7c74e055fc858ecff3ae6f69d1a73ab5e) | `master` | `30ddc4c7c74e055fc858ecff3ae6f69d1a73ab5e` | `docs/` |
| Tools | [i2pd-tools](https://github.com/PurpleI2P/i2pd-tools/tree/ca7ece8da86aa80b58fce6fa64375bfd75cbf843) | `master` | `ca7ece8da86aa80b58fce6fa64375bfd75cbf843` | `tools/` |

## Imported-file rules

- Preserve `docs/LICENSE`, [license notices](about/license.md),
  `tools/LICENSE` and copyright headers in source files.
- Compare each tool with the [tool inventory](tools/provenance.md)
  and `contrib/upstream/tools-files.txt`. The fork supplies its own
  `tools/CMakeLists.txt` and links the in-tree libraries.
- Record documentation imports in
  `contrib/upstream/docs-files.txt` (upstream paths),
  `contrib/upstream/docs-path-map.txt` (renamed upstream paths) and
  `contrib/upstream/docs-extra-files.txt` (license, README and MkDocs).
  Keep locally authored pages outside the import manifests.
- Review changes to examples against the current configuration parser,
  packages and translated guides. Preserve the local navigation in
  `docs/mkdocs.yml`. MkDocs is optional for publishing the guides.

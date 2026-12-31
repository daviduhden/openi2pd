<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Upstream sources and maintenance

openi2pd adapts selected changes from the `openssl` branch of
[PurpleI2P/i2pd](https://github.com/PurpleI2P/i2pd/tree/2b9d7aec32d0db5d69321db43e1a155d03f56479).
The source review through December 30, 2026 ends at
`2b9d7aec32d0db5d69321db43e1a155d03f56479`. This revision identifies
the upstream comparison. For shipped behavior, check the
[release record](releases/4.2.0.md). For exchanges with Java, see the
[reference version](compatibility/java-i2p.md) and
[interoperability matrix](compatibility/interoperability.md).

## What changed in the native router

The [October 18–21 review](https://github.com/PurpleI2P/i2pd/compare/872581fae6e195fa3f6530bd4f61bcd9948747cf...9725b8b227293a796c069ac270fa6b5b47cf9a13)
and [later changes](https://github.com/PurpleI2P/i2pd/compare/9725b8b227293a796c069ac270fa6b5b47cf9a13...2b9d7aec32d0db5d69321db43e1a155d03f56479)
affect these development-tree behaviors.

| Area | Effect |
|---|---|
| [Connections](interoperability/transports.md) | SSU2 checks the session state before processing relay, peer-test and path-challenge messages. Router port selection excludes Intel AMT ports 16992–16995. |
| [Reseeding](user-guide/configuration.md) | SU3 verification is mandatory. A configuration that explicitly disables it is rejected. |
| [HTTP proxies and tunnels](user-guide/services.md) | The proxy distinguishes malformed requests (400), oversized headers (431), internal failures (500), gateway errors (502), service unavailable/no outproxy (503) and timeouts (504). Reserved `proxy.i2p` uses fixed local replies without address-book or blinding side effects; single-label clearnet names are refused before resolution; failed b32 lookups map to 502/504/400 by threshold; and `Set-Cookie` supercookies scoped to `i2p`, `b32.i2p`, `i2p.alt` or `b32.i2p.alt` are stripped. HTTP tunnel headers have a separate 8192-byte limit and reject folded lines. |
| [Network database](interoperability/netdb.md) | Exploration uses an available tunnel pair even for connected peers. Deferred referrals retain the strictest direct-routing permission. Losing the pair after startup cannot switch the lookup to a direct connection. Cached RouterInfo replies follow Java 2.14.1's ordinary-router rule within the one-hour expiry delay, referral replies cap at three peers, `DatabaseLookup` enforces the 512-hash exclusion bound, and `0x12` reply keys are structurally parsed but fail closed with no encrypted reply because the derived KDF is absent. |
| [Java post-2.14.1 address selection](interoperability/netdb.md#storage-and-selection) | Statically adapts Java `ad5c5e91`: skip IPv4-mapped/embedded IPv4 IPv6 literals, let concrete host family override conflicting caps, select deterministically across all valid RouterInfo address candidates, and exclude Yggdrasil SSU2 entries from selection. The required comparison target remains stable Java 2.14.1; mixed validation is pending. |
| [Stored router information](user-guide/configuration.md) | Startup stops if the router cannot enumerate its cache. Check the data directory and its permissions before restarting. An empty, readable cache can still trigger normal reseeding. |
| [Torrent discovery](user-guide/torrents.md) | A public torrent can register locally when this node is a rendezvous point. Stopping or removing the torrent withdraws that registration. Private torrents stay out of DHT and peer exchange. |
| [Piece selection](torrent/snark-compatibility.md) | In rarest-first mode, the client can continue a piece already in progress with that peer. Among equally rare pieces at the highest eligible priority it favors partial downloads. If storage cannot reserve another piece, an existing lower-priority partial piece can finish and free its slot. |
| [Streaming](https://i2p.net/en/docs/specs/streaming/) | When the first data packet arrives late, buffered later packets prevent the initial handshake timeout from discarding the stream. Incoming streams without SYN retain at most 64 saved packets per stream ID. |

The [terminal](user-guide/terminal-interface.md) and
[Android](user-guide/android.md) provide native administration.
Upstream browser-console assets, legacy makefiles and product versions
stay outside these updates. See the [package matrix](packaging/COMPATIBILITY.md)
for compiler requirements and platform coverage.

## Upstream source pins

| Project | URL | Branch | Commit | Local tree |
|---|---|---|---|---|
| Documentation | [i2pd_docs_en](https://github.com/PurpleI2P/i2pd_docs_en/tree/3b734b1cc364ff6972fa37fa28c109ce773e81dd) | `master` | `3b734b1cc364ff6972fa37fa28c109ce773e81dd` | `docs/` (earlier reviewed upstream snapshot plus fork edits and manually ported tunnel-example fixes) |
| Tools | [i2pd-tools](https://github.com/PurpleI2P/i2pd-tools/tree/ca7ece8da86aa80b58fce6fa64375bfd75cbf843) | `master` | `ca7ece8da86aa80b58fce6fa64375bfd75cbf843` | `tools/` |

Read-only GitHub verification on December 30, 2026 found `i2pd_docs_en`
`master` at `3b734b1cc364ff6972fa37fa28c109ce773e81dd` (November 21, 2026)
and `i2pd-tools` `master` at
`75ced5002170d0224d619ed3c2930e149f991fa2` (December 30, 2026). The
documentation comparison pin in `contrib/upstream/sync.sh` follows the
verified documentation tip; `sync.sh --docs` reports the remaining
upstream file diffs for manual review. The tools import, comparison pin
and [tool provenance](tools/provenance.md) remain at the reviewed
`ca7ece8da86aa80b58fce6fa64375bfd75cbf843` snapshot until the newer tool
changes and import manifests are reviewed; do not claim that newer tip is
imported.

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

## Public provenance and internal records

This page records public technical provenance: upstream repositories,
branches, reviewed commits, local path mappings and observable behavior
differences. Maintenance procedures, licensing obligations and attribution
rules are summarized in
[upstream synchronization](maintainers/upstream-synchronization.md).
Internal audit, task and validation identifiers belong in maintainer records,
not in this public provenance page. A reviewed upstream tip that has not been
imported and reviewed is documented as a comparison target only; do not claim
that newer changes are shipped.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: interoperable torrents.
-->

# I2PSnark

Peer connections use I2P streams. Datagram traffic uses
repliable/raw I2P datagrams. Public UDP DHT, DNS and clearnet trackers or
peers are never used.

- Metainfo uses BEP 3 canonical dictionaries. BEP 9 metadata has a
  distinct 1,638,400-byte peer ceiling from the local 8 MiB import bound.
- Paste `maggot://<btih>[:<metainfo-digest>]` into the TUI or Android
  magnet dialog. As in Java 2.14.1 `MagnetURI`, the first field is a
  40-digit hexadecimal or 32-character Base32 v1 hash. The optional
  suffix is ignored after checking for exactly 40 hexadecimal digits.
  Java ignores arbitrary suffixes. The native clients show the topic
  for confirmation before discovery and send an ordinary BTIH magnet.
  This adds no external intent handler or tracker. Exports remain
  standard magnets for Java import. Check both directions with synthetic
  metainfo before relying on compatibility.
- Trackers support I2P HTTP and BEP 15 UDP with bounded deadlines and
  failure ladders. Private torrents never advertise metadata/comments or
  public discovery.
- DHT and PEX exchange only I2P hashes with bounded candidate tables,
  token stores and private-swarm purge.
- Peer scheduling counts actual block bytes, decaying rates, request
  deadlines and verified-completion progress. Check restart behavior for
  magnets, tracker tiers and outstanding requests separately.
- Comments/ratings use the Java `ut_comment` wire with private-swarm
  suppression, local moderation and no HTML/terminal-control output.

See [I2PSnark compatibility](../torrent/snark-compatibility.md) for the
full matrix. The [mixed router tests](test-matrix.md) alone cannot establish
Java peer transfer compatibility.

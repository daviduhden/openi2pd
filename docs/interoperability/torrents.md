<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable torrents.
-->

# I2PSnark

All BitTorrent traffic remains inside I2P destination hashes and
repliable/raw I2P datagrams. Public UDP DHT, DNS and clearnet trackers or
peers are never used.

- Metainfo uses BEP 3 canonical dictionaries; BEP 9 metadata has a
  distinct 1,638,400-byte peer ceiling from the local 8 MiB import bound.
- Trackers support I2P HTTP and BEP 15 UDP with bounded deadlines and
  failure ladders; private torrents never advertise metadata/comments or
  public discovery.
- DHT and PEX exchange only I2P hashes with bounded candidate tables,
  token stores and private-swarm purge.
- Peer scheduling counts actual block bytes, decaying rates, request
  deadlines and verified-completion progress. Creation metadata and
  durable magnets/BEP 12 tiers/endgame remain tracked proposals.
- Comments/ratings use the Java `ut_comment` wire with private-swarm
  suppression, local moderation and no HTML/terminal-control output.

See [I2PSnark compatibility](../torrent/snark-compatibility.md) for the
full matrix and [tests/interop](../../tests/interop/README.md) for
prepared Java/native scenarios.

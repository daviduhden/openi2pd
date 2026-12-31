<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Tracing decisions through the code

* [SAM](../../../docs/interoperability/clients.md). Follow `NegotiateSAMHandshake`
  in `libi2pd_client/SAM.h` from bounds to the selected reply. A well-formed
  range can select no version.
* [I2PTunnel Java config import](../../../docs/user-guide/tunnels.md). Follow
  `TunnelConfigParser.h` normalization through `ClientContext` construction
  and `I2PClientTunnel::SetDelayOpen`/`ActivateForLocalConnection`; verify
  conflict rejection, useSSL/proxy/DCC fail-closed behavior and persistent
  identity reload ownership.
* [netDb](../../../docs/interoperability/netdb.md). In `libi2pd/NetDbRequests.cpp`,
  follow `Explore`, `HandleDatabaseSearchReplyMsg`, `QueueDiscoveredRouter`
  and `RequestRouter`. Both drains pass the stored permission to
  `RequestDestination`. An active lookup for the same key stays independent
  of the new route preference.
* [I2PSnark input](../../../docs/interoperability/torrents.md). `libi2pd/TorrentTopic.h`
  extracts the topic for `tui/main.cpp` and `TorrentsControl.cpp`.
  Android's `TorrentControl.importTopic` gives `TorrentsFragment` the
  same preview. Cancellation must leave the torrent list unchanged.
* [Piece requests](../../../docs/torrent/snark-compatibility.md). In `Torrents.cpp`,
  `SelectNextBlockToRequest` considers the active piece before ranking
  new candidates by ascending peer count, random tie and piece index.
  Failed leases remove candidates from this selection pass only.
* [Route restrictions](../../../docs/user-guide/configuration.md#trust-options).
  NetDb startup shares ConfigureTrustedRoutes across the daemon and library.
  Retained family identifiers alone cannot authorize a first hop.
* [Destination peer lists](../../../docs/interoperability/tunnels.md). Check signed
  I2CP options after primary inheritance and SAM options before sharing.
  Match the adjacent identity at the end of inbound configuration order
  and the beginning of outbound order.
* [Destination start](../../../docs/interoperability/tunnels.md). `ClientDestination::Start`
  records a separate lifecycle flag before starting the LeaseSet service and
  every default or port listener; starting again is idempotent even when a
  listener existed first.
* [Go-away and direct garlic](../../../docs/interoperability/netdb.md). Follow `ShouldSendStoreGoAway`,
  `ShouldSendLookupGoAway` and `MatchesDirectDatabasePeer` through
  `NetDb::HandleDatabaseStoreMsg` and `HandleDatabaseLookupMsg`. A clove of a
  directly received garlic inherits the outer authenticated peer through
  `RouterContext::PostGarlicMessage`; tunnel garlic never supplies that
  authority.

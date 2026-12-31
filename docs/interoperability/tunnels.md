<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable tunnels.
-->

# Tunnels

- Build records map configured hop counts onto the 4/8-entry short
  build table through one planner. Invalid paths fail before writing a
  record byte.
- IV replay filters, clove freshness, transit build replay keys and
  encrypted layers are handled by the router core. These operations are never delegated
  to the storage worker.
- Peer selection applies usability, diversity and family rules.
  The pool holds a weak reference to its custom selector.
- Renewal uses the bounded failure ladder, per-path test deadlines and
  strike accounting. Failed/test-struck paths are never selected.
- Tunnel test state persists across management ticks. Failed paths are excluded from
  LeaseSet publication.

Prepared mixed-router scenarios are listed in
[test-matrix.md](test-matrix.md). See also
[compatibility/interoperability.md](../compatibility/interoperability.md).

## Destination peer policy

Java 2.14.1 [TunnelPeerSelector.selectExplicit](https://github.com/i2p/i2p.i2p/blob/i2p-2.14.1/router/java/src/net/i2p/router/tunnel/pool/TunnelPeerSelector.java)
filters candidates and can shuffle or supplement the set. Native
`explicitPeers` fixes the local-outward sequence. A Java configuration
that treats these as hints requires manual review before import. Native
`trustedRouters` limits the adjacent peer, including custom and reused
paths. Do not rely on another router to enforce this local setting.

A signed I2CP child inherits primary options before list validation.
A SAM subsession shares the primary pool. Conflicts must fail before
session registration. Reconfiguration may omit the lists or repeat
them unchanged. A new policy requires a new destination. Check both
directions of traffic with independently observed adjacent identities.

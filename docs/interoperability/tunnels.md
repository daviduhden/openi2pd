<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: interoperable tunnels.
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

## Java 2.14.1 configuration import

The tunnel parser normalizes Java `TunnelController`/`TunnelConfig` fields
and `option.*` spellings to native keys before validation:
`interface`/`listenPort`/`targetHost`/`targetPort`/`targetDestination`/
`spoofedHost`/`privKeyFile`/`sharedClient`/`proxyList`, proxy
`outproxyType`/`proxyAuth`/`proxyUsername`/`proxyPassword`, Java
`option.i2cp.destination.sigType` to `signaturetype`, generic
`option.i2cp.*`/`i2p.*`/`inbound.*`/`outbound.*`/`crypto.*`/`latency.*`
(including `leaseSetOption.*` and `leaseSetClient.*`), exact Java post/HTTP/
keepalive options, per-port `targetForPort.*`/`spoofedHost.*`, SOCKS
`ipmapping.*`, and `useSSL` to listener `listentls` or backend `ssl`.
`option.i2cp.delayOpen`/`i2cp.delayOpen` is accepted only for TCP/IRC client
destinations (deferred pool demand and keepalive/idle lifecycle for an
exclusive private destination); proxy, UDP and Streamr types reject
`delayOpen=true`. Enabling `useSSL` on proxy or other types without listener
TLS also fails closed. DCC opt-in is consumed while native IRC filters still
refuse DCC/XDCC. Equal aliases collapse; conflicting aliases or direct
duplicates and malformed mapped values reject the parse without echoing
values, and residual unmapped options stay inert. Prepared static coverage:
`test-tunnel-config-input`, `test-i2ptunnel-targets`, `test-i2ptunnel-stop`;
mixed native/Java configuration migration remains pending validation.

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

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
[INTEROPERABILITY.md](../INTEROPERABILITY.md).

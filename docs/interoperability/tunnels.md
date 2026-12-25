<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable tunnels.
-->

# Tunnels

- Build records map configured hop counts onto the 4/8-entry short
  build table through one planner; invalid paths fail before writing a
  record byte.
- IV replay filters, clove freshness, transit build replay keys and
  encrypted layers are core-only; never delegate crypto or tag lookup
  to the storage worker.
- Peer selection applies usability, diversity and family rules;
  custom selectors are weak-owned for the whole call.
- Renewal uses the bounded failure ladder, per-path test deadlines and
  strike accounting; failed/test-struck paths are never selected.
- Tunnel test messages persist across management ticks and are never
  published in LeaseSets while failed.

Prepared mixed-router scenarios are listed in
[test-matrix.md](test-matrix.md). Historical static details are in
[INTEROPERABILITY.md](../INTEROPERABILITY.md).

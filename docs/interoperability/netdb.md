<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable netDb.
-->

# netDb

- RouterInfo and LeaseSet storage enforce canonical artifact names,
  identity-hash binding, signature verification and freshness before
  publication.
- DatabaseStore admission distinguishes tokenless direct, tunnel-origin,
  matched lookup reply, update and reseed sources. Token-bearing
  DatabaseStore down a client tunnel follows Java incremental rules.
- DatabaseLookup targeting uses the shared usable-store predicate; reply
  key `0x12` remains intentionally fail-closed because Java 2.14.1 has no
  sender/KDF.
- LeaseSet receipt metadata (`receivedAsPublished`, `receivedAsReply`)
  and client sub-DB separation remain open (`PROP-2006`); reverse
  blind-data cache remains open (`PROP-2005`).
- Persistence uses ledger/atomic replacement and delegated storage where
  enabled; writer failure never falls back to direct writes.

See [INTEROPERABILITY.md](../INTEROPERABILITY.md) for exact findings and
the parity register for proposal IDs.

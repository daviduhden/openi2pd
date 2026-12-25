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
- LeaseSet receipt metadata (`receivedAsPublished`, `receivedAsReply`,
  optional `receivedBy`) is stored in immutable cache wrappers outside
  shared LeaseSet objects; duplicate/older valid stores merge flags after
  candidate validation, published/current entries alone answer lookups,
  and reply-only entries survive cap trimming. Decrypted encrypted-LS2
  inner entries use default all-false receipts and the destination cache
  is capped at 750 entries. The main NetDb still lacks a pending LeaseSet
  request index, so its stores are classified as unsolicited publications
  (`PROP-2006` partial). The bounded blind-data cache is integrated across
  NetDb, Destination and I2CP with explicit empty-secret marker
  fail-closed behavior, preserved wire blind types and a pure bounded Java
  `router.blindcache.dat` codec; atomic artifact storage/lifecycle wiring
  remains open (`PROP-2005` partial). Future-master `9b12ffe` also gates
  non-self cached RouterInfo lookup replies on floodfill role.
- Persistence uses ledger/atomic replacement and delegated storage where
  enabled; writer failure never falls back to direct writes.

See [INTEROPERABILITY.md](../INTEROPERABILITY.md) for exact findings and
the parity register for proposal IDs.

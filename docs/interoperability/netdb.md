<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable netDb.
-->

# netDb

## Reply routing

Java 2.14.1 `DatabaseLookupMessage.java` reads a TunnelId when bit 0
is present and writes the bit for a supplied tunnel. Its constructor
requires 1 through 0xffffffff. Native netDb and the vector peer reject
truncated prefixes and flagged zero IDs. Native callers with a supplied
path refuse zero before serialization. A direct lookup omits the ID.
`DatabaseStoreMessage.java` writes and accepts zero for
direct acknowledgment when a token is present. The gateway remains
mandatory. See the [I2NP specification](https://i2p.net/en/docs/specs/i2np/).

A useful mixed-network case uses private network ID 42. Run Java and native
requesters against each floodfill implementation with synthetic identities.
Observe direct and tunneled lookup replies and token-bearing store
acknowledgments at the selected gateway. Confirm that a flagged zero
lookup yields no direct reply. Repeat after tunnel replacement. Record
the four outcomes independently of the parser tests.

## Exploratory searches and referrals

For INTEROP-0438, compare Java `ExploreJob`, `MessageWrapper` and
`HandleDatabaseLookupMessageJob` with `RequestedDestination`,
`WrapForFloodfill` and the native lookup handler. A tunneled request
names the return gateway and nonzero tunnel ID. Its exclusion list must
not identify the local router. The recipient's encryption type selects
the garlic envelope. A zero-tag one-time ElGamal envelope is distinct
from ECIES and from the optional reply key inside a lookup.

Keep the strictest direct-routing permission on duplicate or deferred
referrals. Losing a tunnel pair cannot silently switch the search to a
direct connection. Verify the return route, optional encrypted replies
and search termination separately with each floodfill implementation.

## Storage and selection

- RouterInfo and LeaseSet storage enforce canonical artifact names,
  identity-hash binding, signature verification and freshness before
  publication.
- DatabaseStore admission distinguishes tokenless direct, tunnel-origin,
  matched lookup reply, update and reseed sources. Token-bearing
  DatabaseStore down a client tunnel follows Java incremental rules.
- DatabaseLookup targeting uses the shared usable-store predicate. Reply
  key `0x12` remains intentionally fail-closed because Java 2.14.1 has no
  sender/KDF.
- LeaseSet receipt metadata (`receivedAsPublished`, `receivedAsReply`,
  optional `receivedBy`) is stored in immutable cache wrappers outside
  shared LeaseSet objects. Duplicate/older valid stores merge flags after
  candidate validation, published/current entries alone answer lookups,
  and reply-only entries survive cap trimming. Decrypted encrypted-LS2
  inner entries use default all-false receipts and the destination cache
  is capped at 750 entries.

## Lookup state and persistence

Exploratory DatabaseSearchReply referrals keep the originating request's
permission to contact floodfills directly. An already connected peer may
receive the exploration directly without granting that permission for
follow-up RouterInfo lookups. The timer and the next reply both drain
entries with their own policy. Ordinary referrals still require tunnels.
This adapts [upstream 10833e5f9](https://github.com/PurpleI2P/i2pd/commit/10833e5f9)
as a local routing decision. The wire format stays unchanged.

Pending supervisor approval, exercise both drain paths with a Java
floodfill returning unknown hashes. For tunnel-only discovery, withdraw
the tunnels before draining and check that no direct lookup replaces
them. Repeat with an existing connection to the first floodfill.
The native DSRM correlation fixture covers the queue policy and bounds.

[NetDb.cpp](https://github.com/daviduhden/openi2pd/blob/main/libi2pd/NetDb.cpp) indexes pending LeaseSet lookups
by identity. Each registration carries a generation and deadline. A
matching store can complete that generation without canceling a newer
request for the same identity. Test the publication and reply flags
independently when stores are duplicated, delayed or delivered through
client tunnels.

The blind-data cache supports date rollover, pruning, loading and
periodic persistence of `router.blindcache.dat`. A failed read can
suppress writes to protect existing data. Check restart behavior with
both valid and malformed cache files. Treat this file as sensitive.
Delegated storage errors must never trigger direct writes by the router.

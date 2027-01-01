<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: interoperable netDb.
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

The [Java lookup handler](https://github.com/i2p/i2p.i2p/blob/i2p-2.14.1/router/java/src/net/i2p/router/networkdb/kademlia/FloodfillDatabaseLookupMessageHandler.java)
excludes generic and exploratory requests on ordinary routers.
The native dispatcher admits targeted RouterInfo and LeaseSet requests
on visible non-floodfills. Admission still depends on the delivery
path. A lookup received through an inbound tunnel cannot trigger a
reply. A direct message that specifies a return tunnel is a different
case. The worker checks the role, excluded peers, freshness, privacy
and reply policy before answering.

`DatabaseLookup` accepts 0 through 512 excluded peer hashes, matching
Java's serialization limit. A count above 512 or a truncated hash list
is rejected before the lookup throttle is charged, and a failed decode
never partially clears or fills the caller's exclusion set. Native
lookup builders return no message when more than 512 exclusions would
be encoded instead of emitting a zero-exclusion request.
`DatabaseSearchReply` responses cap referrals at three peers for both
exploratory and closest-floodfill fallback (the larger 16-entry bound is
only for incoming search-reply parsing and per-destination referral
retention).

Java 2.14.1 `HandleDatabaseLookupMessageJob` answers the local router's
own RouterInfo and any fresh cached RouterInfo within the one-hour
expiry delay, independent of whether the local router or requested record
is a floodfill. Ordinary routers therefore may answer a targeted
RouterInfo lookup from cache over an allowed reply route; hidden mode,
unreachable records, authenticated route/session requirements and lookup
throttling still apply. This differs from older withholding behavior and
is a static source adaptation pending mixed-router validation.

On an ordinary router a direct reply without a return tunnel needs
the authenticated originating peer and its still-registered session.
Queuing a reply cannot open a new connection. A hidden ordinary router
does not answer. The optional `netdb.correctfloodfill` setting permits
a rate-limited correction to that same peer. It defaults to off. A clove
of a garlic received directly from a peer inherits that outer authenticated
peer and session; a clove of a tunnel-delivered garlic receives no route
authority and is dropped.

A non-floodfill returns its own RouterInfo as a go-away after a direct
store acknowledgement and after a non-floodfill search reply, unless the
router is hidden or the stored key is its own. The follow-up has its own
route check and queue budget. Verify both directions against Java 2.14.1
in an isolated network; the helper unit fixtures do not prove the wire
path.

Compare Java `ExploreJob`, `MessageWrapper` and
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
- DatabaseLookup targeting uses the shared usable-store predicate. Java
  2.14.1 structurally accepts reply key `0x12` as a 32-byte X25519 public
  key with no tag count. The native parser records that form as parse-only
  but refuses to select an encrypted reply because the proposal-154
  derived KDF is absent, and never falls back to cleartext; the request is
  rejected before lookup throttling. The checked-in vector remains a
  documented `known_gap`, not a completed parity result; see the
  [fixture inventory](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/FIXTURES.md).
- RouterInfo parsing retains every valid address candidate in wire order
  (bounded by the 16-address parser limit) in addition to the legacy
  per-family slots, and selection evaluates all candidates with
  deterministic static-key, endpoint/prefix and published ranking.
  IPv6 literals containing an embedded IPv4 address (for example
  `::ffff:192.0.2.1` and dotted forms) are skipped for transport selection
  so they cannot be selected as either family or misclassify an MTU; a
  concrete host family also overrides conflicting address caps, while
  host-less entries use their caps. SSU2 has no Yggdrasil mesh transport:
  a Yggdrasil SSU2 address is retained only for diagnostic listing and
  never contributes `SSU2V6` or becomes selectable; NTCP2 keeps its
  separate Yggdrasil mesh slot. This statically adapts Java post-2.14.1
  `ad5c5e91` without claiming a mixed-run result.
- LeaseSet receipt metadata (`receivedAsPublished`, `receivedAsReply`,
  optional `receivedBy`) lives in the cache entry. The cache updates
  it under its lock, independently of the shared signed LeaseSet.
  Duplicate or older valid stores merge flags after
  candidate validation, published/current entries alone answer lookups,
  and reply-only entries survive cap trimming. Decrypted encrypted-LS2
  inner entries use default all-false receipts and the destination cache
  is capped at 750 entries.

## Lookup state and persistence

Exploration uses a pair of exploratory tunnels even for an already
connected peer. Only an unrestricted non-floodfill may use direct
bootstrap before it has a pair and while both directions are absent.
A partial pair or a later outage defers discovery. The timer and the
next reply preserve each referral's routing restrictions. Ordinary
referrals still require tunnels.
This adapts [upstream 10833e5f9](https://github.com/PurpleI2P/i2pd/commit/10833e5f9)
as a local routing decision. The wire format stays unchanged.

The final `from` field of a DatabaseSearchReply (DSRM) cannot establish
sender identity by itself. A RouterInfo or exploration request records
the queried peer and its direct or inbound tunnel route. Replies must
match an attempt registered before receipt. A late reply cannot advance
a newer attempt. A client LeaseSet lookup has a separate encrypted reply
path and accepts one referral from its current peer. Both parsers
check the entire message and retain at most 16 hints for follow-up.

Exercise both drain paths with a Java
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

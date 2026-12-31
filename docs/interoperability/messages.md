<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable I2NP messages.
-->

# Messages

The wire inventory follows the I2NP message table published with Java
2.14.1.

- Header fields, compact date rounding and checksum behavior are
  validated on both serialize and parse paths. Opaque forwarding does
  not have the same checksum contract as local conversion. A compact
  4-byte expiration reconstructs as `seconds * 1000 + 500` ms and the
  writer rounds `(expiration + 500) / 1000` with saturation at the
  32-bit seconds and millisecond-addition bounds. Reconstructed clove
  messages preserve that compact expiration, clamped to the compact
  maximum.
- `DatabaseLookup`, `DatabaseStore` and `DatabaseSearchReply` enforce
  bounded lengths, expiration windows and identity-key binding.
  `DatabaseLookup` admits 0 through 512 excluded peer hashes and rejects
  a larger or truncated list before lookup throttling or any partial
  replacement; lookup builders fail closed rather than silently emitting
  a zero-count exclusion list. A `DatabaseSearchReply` emitted by the
  router carries at most three referrals (the larger 16-entry bound applies
  only to incoming search-reply parsing and per-destination referral
  retention).
- DatabaseLookup reply key `0x12` is structurally parsed as a 32-byte
  X25519 public key with no tag count. Its derived reply KDF is not
  implemented, so valid or truncated `0x12` requests are rejected
  fail-closed with no encrypted or cleartext reply; the checked-in vector
  remains a pending `known_gap`, not parity evidence.
- RouterInfo options are single length-prefixed values. `pq=4,3` is
  encoded as `0x03 '4' ',' '3'`.
- Garlic clove parsing applies mode-specific fields, bounded delay
  instructions, freshness, duplicate suppression by message ID and
  expiration, and a closed clove-type allowlist. LOCAL and DESTINATION
  cloves use the generic mode-specific allowlist, which rejects nested
  garlic (type 11) in every path. ROUTER and TUNNEL instructions apply
  Java `InboundMessageDistributor`'s stricter targeted type filter before
  any local or forward dispatch: only `DatabaseStore`,
  `DatabaseSearchReply`, `DeliveryStatus`, `TunnelBuildReply`,
  `VariableTunnelBuildReply` and `ShortTunnelBuildReply` are admitted;
  `DataMessage`, `DatabaseLookup`, nested garlic, tunnel cells,
  `TunnelGateway` and tunnel build requests are discarded.
- A ROUTER clove addressed to the local router is delivered locally
  through the router clove handler with its original expiration and
  enclosing tunnel-origin metadata preserved. A ROUTER clove for another
  router forwards directly when the enclosing garlic arrived directly,
  or through an outbound tunnel when it arrived through a tunnel. TUNNEL
  cloves forward to the named gateway and tunnel ID through an outbound
  tunnel for a tunnel-origin garlic or directly for a direct garlic.
  Tunnel-origin ROUTER forwarding and TUNNEL forwarding extend an older
  valid expiration to at least 20 seconds from now; direct/local delivery
  preserves the original expiration. Remote forwarding cannot dispatch
  through an absent tunnel pool.
- DeliveryStatus is 12 payload bytes. DataMessage declares its full
  payload.

The production parser harness and checked-in vectors live under
[tests/interop](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/README.md). Additional
findings are in
[compatibility/interoperability.md](../compatibility/interoperability.md).

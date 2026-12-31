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
  not have the same checksum contract as local conversion.
- `DatabaseLookup`, `DatabaseStore` and `DatabaseSearchReply` enforce
  bounded lengths, expiration windows and identity-key binding.
- RouterInfo options are single length-prefixed values. `pq=4,3` is
  encoded as `0x03 '4' ',' '3'`.
- Garlic clove parsing applies mode-specific fields, bounded delay
  instructions, freshness and a closed clove-type allowlist.
- DeliveryStatus is 12 payload bytes. DataMessage declares its full
  payload.

The production parser harness and checked-in vectors live under
[tests/interop](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/README.md). Additional
findings are in
[compatibility/interoperability.md](../compatibility/interoperability.md).

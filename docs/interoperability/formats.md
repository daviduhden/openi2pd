<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable formats.
-->

# Formats

| Format | Exposure | Contract |
|---|---|---|
| Destination key file | Private | Contains secret keys. Share only the public destination |
| RouterInfo | Public | Signed record, canonical addresses/options, artifact name bound to identity hash |
| LeaseSet / LeaseSet2 / EncryptedLeaseSet / MetaLeaseSet | Public | Signed records, freshness, encryption/blinding rules |
| SU3 reseed archive | Public signed update | DSA-SHA1 (where provider policy permits SHA-1/DSA), RSA, ECDSA and Ed25519/RedDSA verification before trust |
| Metainfo `.torrent` | Share selectively | BEP 3 bencode. Info bytes retained for infohash |
| Magnet link | Share selectively | I2P-only infohash/metadata rules. No clearnet fallback |
| Address book files | Mixed | `hosts.txt`, `addresses.csv`, subscriptions, tombstones, origin sidecar |
| Configuration | Local | Typed keys/bounds. No generic writer from TUI/IPC |
| Torrent resume/state | Private | Versioned native state. Atomic replacement and bounds |

An I2P client can exchange a destination or torrent without sharing
local state. Back up private keys, configuration and resume files before
migration. Never assume a native private file can be copied into a Java
profile. See [known differences](known-differences.md). Native/Java
migration of keys, configuration, metainfo and resume state has no automatic
conversion path; Java tunnel section field/`option.*` alias normalization is
static parser support only. Mixed migration remains a pending scenario in the
[parity validation register](../compatibility/known-limitations.md#pending-mixed-role-and-migration-scenarios).

## Evidence status and pending formats

The checked-in parser fixtures retain historical `i2p-2.13.0` corpus
provenance at `9134f808337b401e8e53c73734c81fab04280c9d`. The static
validator checks their hashes and Java citations against that corpus; it does
not establish `i2p-2.14.1` target behavior. The current target
`i2p-2.14.1` at `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` is pinned in
source, but no fixture re-derivation or differential/loopback run is
recorded for the current tree. The following formats have prepared or static
coverage only and remain pending tests/scenarios:

| Format or protocol | Current static/checked-in status | Pending validation |
|---|---|---|
| SAM 3.3 | HELLO negotiation vectors include 3.3-only; session/subsession add/remove is Dynamic/Capture | Run SAM 3.3 session, `ADD`/`REMOVE`, FORWARD/ACCEPT/RAW and subsession scenarios on both bridges |
| MetaLeaseSet (type 7) | Native parse/store/serve code exists statically; Java-generated fixtures are Capture | Capture valid/malformed records and cross-type earliest-date replacement against Java |
| DLM/DatabaseLookup reply key `0x12` | Checked-in vector is `known_gap`: Java accepts the 32-byte public-key form; native structurally parses it as parse-only and fails closed with no encrypted reply because the proposal-154 derived KDF is absent | Keep the fail-closed no-encrypted-response behavior; deriving the KDF remains pending and is not a parity pass |
| DSRM sender binding | Layout vectors checked in; unqueried-sender binding fixture is Capture | Capture sender-binding cases and verify rejection/queue behavior on Java/native floodfills |
| Tunnel-build time windows | Boundary templates only; encrypted records are Capture | Capture ElGamal/ECIES/short records and test both directions at window limits |
| I2CP BlindingInfo / HostLookup | Hash HostLookup and BlindingInfo vectors checked in; option/auth variants are Capture/Dynamic | Run types 2/3/4 and type 42 destination/key/host/DH/PSK/secret, timeout, rollover and grant-scope scenarios |
| Datagram2 / Datagram3 | Static C++ paths only; `d2-*` and `d3-*` fixtures are Capture/Dynamic | Capture minimum, options, offline signature, malformed and first-contact cases and compare with Java |

See the [interoperability validation guide](validation.md#current-target-and-fixture-statuses)
and [fixture matrix](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/FIXTURES.md)
for provenance and capture rules. No row above claims a pass.

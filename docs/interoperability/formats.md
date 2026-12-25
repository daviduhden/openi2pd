<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable formats.
-->

# Formats

| Format | Public / private | Contract |
|---|---|---|
| Destination key file | Private | I2P base64 destination plus key layout; atomic private write |
| RouterInfo | Public | Signed record, canonical addresses/options, artifact name bound to identity hash |
| LeaseSet / LeaseSet2 / EncryptedLeaseSet / MetaLeaseSet | Public | Signed records, freshness, encryption/blinding rules |
| Metainfo `.torrent` | Public | BEP 3 bencode; info bytes retained for infohash |
| Magnet link | Public | I2P-only infohash/metadata rules; no clearnet fallback |
| Address book files | Mixed | `hosts.txt`, `addresses.csv`, subscriptions, tombstones, origin sidecar |
| Configuration | Local | Typed keys/bounds; no generic writer from TUI/IPC |
| Torrent resume/state | Private | Versioned native state; atomic replacement and bounds |

Persisted changes require a migration/versioning plan and specification
reference. Public formats must remain readable by Java 2.14.1; native
private formats must fail closed on malformed or future input.

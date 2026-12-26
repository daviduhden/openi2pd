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
| Metainfo `.torrent` | Share selectively | BEP 3 bencode. Info bytes retained for infohash |
| Magnet link | Share selectively | I2P-only infohash/metadata rules. No clearnet fallback |
| Address book files | Mixed | `hosts.txt`, `addresses.csv`, subscriptions, tombstones, origin sidecar |
| Configuration | Local | Typed keys/bounds. No generic writer from TUI/IPC |
| Torrent resume/state | Private | Versioned native state. Atomic replacement and bounds |

An I2P client can exchange a destination or torrent without sharing
local state. Back up private keys, configuration and resume files before
migration. Never assume a native private file can be copied into a Java
profile. See [known differences](known-differences.md).

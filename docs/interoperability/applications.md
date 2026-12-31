<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable applications.
-->

# Applications

| Application | Native surface | Interoperability boundary |
|---|---|---|
| Address book / SusiDNS | AddressBook core, TUI, Android admin, signed review queue | `hosts.txt`, `addresses.csv`, subscriptions, destinations |
| Reseed | Verified SU3/ZIP fetch, local/import sources; SU3 verifies DSA-SHA1 (where provider policy permits), RSA, ECDSA and Ed25519/RedDSA signatures | Java trust directories, certificates/revocations split. TLS stricter than Java |
| I2PControl | Native JSON/HTTPS listener + TUI/Android admin | Java-compatible error objects and metrics. Native hashed credential format differs deliberately |
| I2PSnark | Native torrent engine, TUI, Android SAF | BEP 3/9/10/12/15/19 over I2P only. See [torrents.md](torrents.md) |
| Mail | Bounded native mail client and Android Views client | POP3/SMTP local I2P tunnel path, read-only IMAP, MIME/HTML safe projection, optional OpenPGP. SusiMail bidirectional delivery and live IMAP remain unverified |
| IRC | Native C++23 client and Android isolated session | IRC/IRCv3 over an ircclient tunnel, multi-network on desktop, optional OTRv3 private messages and SMP. Android has no OTR, multi-network or background session |
| OTR / OpenPGP | Optional desktop libotr 4.x v3 and GPGME providers | OTR covers private IRC queries only; OpenPGP covers PGP/MIME mail only. Keys are independent from router and I2P identities; Android has no native OTR/OpenPGP provider |
| Static site/service tunnels | HTTP/IRC/Streamr server tunnels | Routes traffic to a configured service |

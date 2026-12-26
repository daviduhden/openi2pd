<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable applications.
-->

# Applications

| Application | Native surface | Interoperability boundary |
|---|---|---|
| Address book / SusiDNS | AddressBook core, TUI, Android admin, signed review queue | `hosts.txt`, `addresses.csv`, subscriptions, destinations |
| Reseed | Verified SU3/ZIP fetch, local/import sources | Java trust directories, certificates/revocations split. TLS stricter than Java |
| I2PControl | Native JSON/HTTPS listener + TUI/Android admin | Java-compatible error objects and metrics. Native hashed credential format differs deliberately |
| I2PSnark | Native torrent engine, TUI, Android SAF | BEP 3/9/10/12/15/19 over I2P only. See [torrents.md](torrents.md) |
| Mail | Bounded mail component | POP3/SMTP local tunnel path. Mailbox and MIME coverage is partial |
| Static site/service tunnels | HTTP/IRC/Streamr server tunnels | Routes traffic to a configured service |

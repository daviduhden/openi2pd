<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable applications.
-->

# Applications

| Application | Native surface | Interoperability boundary |
|---|---|---|
| Address book / SusiDNS | AddressBook core, TUI, Android admin, signed review queue | `hosts.txt`, `addresses.csv`, subscriptions, destinations; conflict persistence/view under `PROP-2024` |
| Reseed | Verified SU3/ZIP fetch, local/import sources | Java trust directories, certificates/revocations split; TLS stricter than Java |
| I2PControl | Native JSON/HTTPS listener + TUI/Android admin | Java-compatible error objects and metrics; native hashed credential format differs deliberately |
| I2PSnark | Native torrent engine, TUI, Android SAF | BEP 3/9/10/12/15/19 over I2P only; see [torrents.md](torrents.md) |
| SusiMail-equivalent | Bounded mail component | POP3/SMTP local tunnel path; expanded mailbox/MIME scope tracked by `PROP-2010`/`PROP-2023` |
| Static site/service tunnels | HTTP/IRC/Streamr server tunnels | Content served natively; no Jetty or web admin console |

Any new application must keep credentials, provider diagnostics and
private destinations out of logs and must use the typed administrative
boundary rather than arbitrary command execution.

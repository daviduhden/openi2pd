<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Feature parity summary

openi2pd implements native equivalents of the common Java I2P router and
client tasks without a JVM. The table below is a short guide to the native
surfaces and the main limits; each linked detailed reference covers the
underlying checks and caveats.

| Task | Native surface | Important limits |
|---|---|---|
| Route I2P traffic | C++23 daemon with NTCP2 and SSU2 | Available cryptographic modes depend on the selected OpenSSL or LibreSSL provider |
| Route transports through a proxy | NTCP2 and SSU2 transport proxy support | Per-transport configuration; SSU2 requires a numeric SOCKS5 proxy and numeric relay |
| Embed the router | `libi2pd` C++ libraries, checked C entry points and Go bindings | One process must hold the data directory; worker options require the daemon |
| Connect applications | HTTP/SOCKS proxies, I2PTunnel, SAM and I2CP | Check session style, port handling and command coverage for each client |
| Administer the router | Terminal UI, command line, local IPC and Android UI | Java console plugins cannot run; local administrative protocols are not remote APIs |
| Resolve names | Address book, subscriptions and local aliases | A local alias is not a globally verified identity; HTTPS subscriptions use stricter TLS policy |
| Transfer files | Native BitTorrent engine, TUI and Android SAF storage | I2P peers and trackers only; no clearnet fallback; storage and discovery differ from Java |
| Use optional mail or IRC | `i2pd-mail`, `i2pd-irc` and Android screens | Android mail uses transient tunnel keys and session-only drafts/cache; Android IRC lacks OTR, multi-network and background sessions; Windows OpenPGP is in-process |
| Isolate storage | Role-specific privilege-separation workers | Availability depends on platform and configuration; the core retains some network and write authority |

## Scope of the parity program

The [interoperability summary](interoperability.md) and
[known limitations](known-limitations.md) track the reviewed operations,
implementation gaps and pending mixed-role scenarios. The public summary is:

- Native source paths and static reviews do not establish runtime behavior.
- The comparison target is Java `i2p-2.14.1`; the checked-in parser corpus is
  historical `i2p-2.13.0` provenance.
- Current-source mixed exchanges and device/emulator runs remain pending
  until a recorded run on the exact revision is available.
- Optional mail and IRC clients are desktop or Android features; they are not
  part of the router library or the JNI router path.

See [known limitations](known-limitations.md) for the user-facing list of
remaining gaps and [interoperability](interoperability.md) for the wire
comparison matrix.

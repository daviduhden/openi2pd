<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Native features and Java equivalents

See the [reviewed operations](parity/inventory.md) and [coverage limits](parity/coverage.md).

Use this table to choose a client or deployment model. It describes the
development tree. Check the release notes before relying on a new feature.

| Task | Native interface | Limits |
|---|---|---|
| Route I2P messages | C++ daemon, NTCP2 and SSU2 | Provider support determines available cryptographic modes. |
| Route transports through a proxy | [NTCP2 and SSU2](interoperability/transports.md) | The proxy applies per transport. SSU2 requires a numeric SOCKS5 proxy and a numeric relay. |
| Embed the native router | C++, checked C entry points and Go | Hold the [data directory](security/process-capabilities.md) exclusively. Worker options require the daemon. |
| Connect an application | [Proxies and tunnels](user-guide/services.md), SAM, I2CP | Check the specific command, session style and port behavior. |
| Manage the router | [Terminal](user-guide/terminal-interface.md), command line and [Android](user-guide/android.md) | Java console plugins cannot run in the native interface. |
| Recover Android defaults | Startup retries incomplete asset installation and preserves existing configuration files | Certificate updates replace files individually. An interrupted update can leave the set incomplete until the next successful start. |
| Send control requests | [i2pdctl](tools/i2pdctl.md) over I2PControl | HTTP POST requires one decimal Content-Length and no Transfer-Encoding. |
| Resolve names | Local address book and subscriptions | A local alias is not a globally verified identity. |
| Transfer files | [Native torrents](user-guide/torrents.md) | I2P peers only. Check storage and discovery differences before moving data. |
| Isolate storage | [Role-specific workers](security/process-capabilities.md) | Availability depends on platform and configuration. The core retains some write access. |

| Java reference | Revision |
|---|---|
| Current target tag | `i2p-2.14.1` |
| Target commit (peeled tag) | `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` |
| Tag object | `1e85daffd1d5ab4add91a0fc7af30525dcca2808` |

## Recent static corrections

The development tree also carries static corrections pending CI in
[BUILD-REGRESSIONS](BUILD-REGRESSIONS.md): destination listeners registered
before start now activate the LeaseSet service, direct-garlic cloves retain
sender-bound netDb authority, non-floodfill go-away RouterInfo replies are
restored, SSU2 and tunnel-test provider failures fail closed per packet or
job, TUI administrative receipts accept only their own fields, Android
autostart stays usable during configuration loading, PGP/MIME enforces one
32-part tree budget, Windows private reads pin the data directory and all
ancestors, policy-only Windows worker roles refuse before process creation,
TUI receipts validate accepted/error/unknown/foreign fields, tracker initial
jitter scales in 50-torrent batches, RPC table headers stay aligned and JSON
paths use UTF-8, and experimental Unix port archives retain hidden files
except `.git`. Nested garlic cloves are rejected as a documented hardening
divergence from Java 2.14.1. None of these source corrections has runtime
evidence yet.

See [how features are compared](parity/README.md) and
[communication between implementations](INTEROPERABILITY.md).

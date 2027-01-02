<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Frequently asked questions

## Which version is current?

The latest published stable release is **4.3.1**. Read the
[4.3.1 release notes](../releases/4.3.1.md) for the display-name update,
validation maintenance and platform notes. The earlier
[4.3.0 release notes](../releases/4.3.0.md) describe the branding/accessibility
refresh, Android storage migration, platform hardening and optional native
mail/IRC clients; manual visual, PE-resource/installer and device-only
Android checks remain pending. Run `i2pd --version` to check an installed
binary. Fixes are delivered through new immutable
`vX.Y.Z` tags on `main`; older release lines are not maintained.
See [SECURITY.md](https://github.com/daviduhden/openi2pd/blob/main/SECURITY.md).

## Does starting the router route every application through I2P?

No. Configure a compatible application or use a local proxy. Starting the
router leaves your browser and system routes unchanged. Start with
[your first connection](getting-started.md). Use a separate browser profile
so other browsing keeps its own settings and restore the previous proxy
settings afterward.

## How do I connect a browser or application?

On desktop defaults, use the HTTP proxy at `127.0.0.1:4444`, the SOCKS5 proxy
at `127.0.0.1:4447` (with proxy-side hostname resolution), or SAM at
`127.0.0.1:7656`. Check [configuration](configuration.md) for the active
settings; Android client-service defaults and initial states may differ. Keep
listeners on loopback and see [services and tunnels](services.md) for custom
client and server tunnels. SAM and I2CP support optional authentication and
TLS, but authentication alone does not encrypt SAM traffic.

## Does I2P guarantee anonymity?

No. Applications can disclose identity through accounts, content, browser
fingerprints or connections outside I2P. A destination's keys also link
activity when reused or published. Keep local control services private and
review [service settings](services.md) and the
[security limitations](../security/limitations.md) before exposing any
application.

## Why is a running service unable to reach a site?

The router needs peer records and working tunnels; a destination can also be
offline. Check several trusted destinations, the clock, Internet access and
router status before editing settings. See
[troubleshooting](troubleshooting.md) and the
[terminal interface](terminal-interface.md) views for connections, tunnels
and logs.

## Where are the configuration and data files?

Personal Unix instances normally use `~/.i2pd`; packaged Linux services use
`/etc/i2pd/i2pd.conf` and `/var/lib/i2pd`; OpenBSD services use `/var/i2pd`;
Windows uses `%APPDATA%\i2pd`; Android uses its app-specific `open-i2pd`
storage. `--datadir` overrides the default. Keep the directory and key files
private, keep the zero-length `i2pd.lock` in place while the router may be
active, and stop the router before copying state. See
[installation](install.md#upgrade-and-recovery) and
[administration](../administration/README.md).

## How do I stop or reload the router?

For a personal foreground instance, Ctrl+C (`SIGINT`) requests a graceful
transit-tunnel drain of up to ten minutes; `SIGTERM` is a prompt ordered
shutdown. For a systemd service, use `sudo systemctl stop i2pd.service` (the
packaged unit sends `SIGINT` and allows 660 seconds). `HUP` or
`systemctl reload i2pd.service` reloads tunnel configuration only; restart
after changing the main configuration file. See [running OpenI2Pd](run.md).

## Is there still a web console on port 7070?

No. The HTTP administrative console has been removed. Use `i2pd-tui` over its
private local Unix socket or Windows named pipe. I2PControl is disabled by
default; if enabled, keep it private and use a unique password or hashed
credential artifact. The optional torrent JSON-RPC listener is also
loopback-only and disabled by default.

## Can I use the non-interactive `i2pd-tui --query` or `--apply` commands?

Only if `i2pd-tui --help` lists them. These modes are part of the published
4.3.0 and 4.3.1 releases. On older builds use the interactive terminal, or configure a
private I2PControl endpoint and `i2pdctl` if installed. See
[single commands and JSON](command-line.md) and
[service status from the command line](services.md#read-router-status-from-the-command-line).

## Are mail and IRC included?

The default packages do not include the optional native Unix mail
(`i2pd-mail`) and IRC (`i2pd-irc`) clients. They are opt-in build components
in the 4.3.0 and 4.3.1 releases (`I2PD_BUILD_MAIL=ON`, `I2PD_BUILD_IRC=ON`,
with optional OpenPGP or OTR providers), and older 4.2.0 packages did not
provide these profiles; they may be absent from a package or Android build. Windows native mail/IRC paths are source-reviewed only, not
staged by the release helper and require Windows validation. See
[mail](mail/README.md) and [IRC](irc/README.md).

## Why does a torrent have no peers?

The native BitTorrent client uses I2P peers, trackers and I2P-only discovery.
Ordinary Internet trackers, DHT nodes and magnets cannot supply peers. Make
sure a `torrents` tunnel or Android session is configured and writable, then
check the transfer details and trackers. See
[sharing files over I2P](torrents.md).

## Can I replace the Java router without changing my setup?

Check the [feature comparison](../compatibility/feature-parity.md),
[Java interoperability](../compatibility/interoperability.md) and
[known differences](../interoperability/known-differences.md) first. Preserve
existing configuration and keys, and avoid sharing a writable data directory
between implementations. Full Java parity is not claimed; for new tunnels to
Java 2.14.1 Streaming, keep the default 256-byte destination encryption key
field (`cryptotype=0`).

## How should I report a problem or vulnerability?

Use [GitHub issues](https://github.com/daviduhden/openi2pd/issues) for
ordinary bugs and include the platform, exact version, installation method
and first sanitized diagnostic. Never include keys, credentials, addresses,
torrent names, magnets or full logs. Report suspected vulnerabilities
privately through
[GitHub Private Vulnerability Reporting](https://github.com/daviduhden/openi2pd/security/advisories/new)
and follow [SECURITY.md](https://github.com/daviduhden/openi2pd/blob/main/SECURITY.md).

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: openi2pd 4.2.0 release notes.
-->

# openi2pd 4.2.0

This release builds on [4.1.0](https://github.com/daviduhden/openi2pd/releases/tag/v4.1.0). The signed tag points to [083c2f235](https://github.com/daviduhden/openi2pd/commit/083c2f2357a6ffb9a871787410053f7f80e20a60).

## Highlights

Operators can preview supported settings before applying them, review Sybil reports and inspect destination identity patterns in native interfaces. Torrent users can set separate transfer limits for tunnels and peers and choose ordered tracker tiers. Android can create torrents through the Storage Access Framework broker.

## Router and I2P compatibility

The router advertises I2P version 0.9.71 on network 2. The comparison target remains I2P Java 2.14.1. Database lookups check reply tunnel IDs, LeaseSet publication checks serialization bounds, and the router persists blinded lookup data. SSU2 can send firewall keepalives without extending the session's activity lifetime. I2CP tracks pending delivery notifications, handles reliability settings and chooses the LeaseSet request format according to client capabilities.

[Mixed-router tests](https://github.com/daviduhden/openi2pd/actions/runs/52054829563) passed with OpenSSL 3 and 4, including I2CP round trips and proxy and tunnel exchanges in both directions. The [interoperability matrix](https://github.com/daviduhden/openi2pd/blob/v4.2.0/docs/interoperability/test-matrix.md) separates reference vectors from live communication. Full Java application parity, transport renewal under load and Java I2PSnark transfers remain unverified.

For new tunnels connecting to Java 2.14.1 Streaming, use the default 256-byte destination encryption key field (`cryptotype=0`). Java's Streaming signature check fails with a 32-byte type-4 identity key. LeaseSet2 encryption can still use X25519. Keep existing keys intact. Changing a destination identity changes its address.

## Security and reliability

- SOCKS5 connections through an upstream proxy now accept the full unsigned domain length and reject malformed reply headers. The final client reply and buffered data share the original handshake timeout.
- Numeric bandwidth limits use checked unit conversions. The congestion calculation keeps high rates from wrapping to a low percentage. Transit tunnel requests now use the configured `share` of router bandwidth for both minimum admission and available capacity. Published byte rates saturate at 4,294,967,295 bytes per second. Restarting the router resets the sampling windows and discards stale callbacks for periodic bandwidth, peer and ban-list updates.
- I2PControl migrates a legacy password to a salted credential record when that record is absent. A storage failure can require operator recovery. The record is specific to openi2pd.
- HTTPS address-book subscriptions verify hostnames and certificates. Redirects stay inside I2P and cannot downgrade HTTPS.
- Streaming and HTTP server tunnels enforce admission and request limits. Keep-alive requests undergo individual policy checks.
- Storage workers can read fixed router files and list bounded Sybil report history through IPC version 8. Isolation depends on the configured platform and role. The core retains sensitive capabilities.

## Native BitTorrent

The client adapts its request queue to peer responses, bounds tracker retries and separates disk preparation from service-thread updates. Peer metadata exchange has a 1,638,400-byte limit. Local metainfo keeps its 8 MiB limit. Discovery and transfers stay inside I2P. Private swarms retain restrictions on peer discovery and exchange.

## Terminal and Android interfaces

Live configuration previews use short-lived, single-use tickets. Identity diagrams help compare addresses visually. Verify the full destination before trusting a new identity. Android adds tracker tier selection, creation cancellation and stricter document grant handling. Ambiguous permission changes can require a router process restart.

## Upgrading from 4.1.0

1. Stop the service and allow outstanding writes to finish. Back up configuration, identities, private keys, destinations, address book, router state, torrent settings, resume files and payloads together. Preserve ownership and permissions. Check any custom `bandwidth` value. A nonempty invalid setting or a rate below 1 KB/s after conversion now selects class L (48 KB/s). See the [configuration reference](https://github.com/daviduhden/openi2pd/blob/v4.2.0/docs/user-guide/configuration.md).
2. Install matching daemon, worker, tool and TUI packages. Keep existing service accounts and paths. Restart all workers together because 4.1.0 used IPC version 6.
3. On Android, install only an update signed by the existing production certificate for `dev.uhden.i2pd`. Keep app data and provider grants. The arm64-v8a version code is 4020003.
4. Verify identities, tunnel configuration, authentication and paused torrent state before resuming transfers. For rollback, stop the router and restore the matching software and offline backup together.

## Packaging and known limits

The tree includes Debian-family, Fedora, Arch and Artix packaging and local Gentoo, Guix and Nix templates. Linux Homebrew uses a verified release source archive. Mac support, FreeBSD builds, Windows installer upgrades and Android signing for additional ABIs have no release claim. A package build alone cannot establish SELinux enforcement or Atomic upgrade behavior.

## Validation

The [recovery run](https://github.com/daviduhden/openi2pd/actions/runs/52054829405) exercised an upgrade from 4.1.0, preserved router and transport keys, and completed a 30-minute soak. [Sanitizers and fuzz smoke tests](https://github.com/daviduhden/openi2pd/actions/runs/52054829460) passed. Keep backups for package, Android and torrent migrations. The daemon test covers only its own state.

## Downloads and verification

- Linux x86_64 and OpenBSD amd64 users can download the corresponding component or installation archive. Windows x86_64 ships as a ZIP with runtime libraries and offline help.
- Use matching distro and architecture files for Debian, Devuan and Ubuntu. The musl package is a separate alternative. Fedora packages include the distribution number in their release field. Rawhide, testing and unstable builds are for those distributions only.
- For Arch or Artix, choose one prefix for all packages, including the matching init package on Artix. The prefix distinguishes files from different builds. Install the selected local files with `pacman -U`.
- The [signed Android APK](https://github.com/daviduhden/openi2pd/actions/runs/52060925355) targets arm64-v8a. Verify certificate SHA-256 `7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`.
- For builds from source use `openi2pd-4.2.0-source.tar.gz`. The SPDX document describes GitHub's dependency graph. It does not inventory every library in the binaries.

Download both checksum lists and verify your selected files before installation. With GNU coreutils, run these commands from the download directory.

```sh
sha256sum --ignore-missing -c SHA256SUMS
sha512sum --ignore-missing -c SHA512SUMS
```

Check for an OK result for each file you selected.

## Full changelog

[Change summary](https://github.com/daviduhden/openi2pd/blob/main/CHANGELOG.md) · [Compare v4.1.0 and v4.2.0](https://github.com/daviduhden/openi2pd/compare/v4.1.0...v4.2.0)

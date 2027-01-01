<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# OpenI2Pd

![OpenI2Pd — native C++23 I2P router](assets/branding/github/banner.svg)

## Overview

OpenI2Pd is a native C++23 I2P router. [I2P](https://i2p.net/) is an
overlay network that carries messages between endpoints through encrypted
tunnels. OpenI2Pd lets you browse I2P sites, publish services and share
files with other I2P users. It runs as a long-lived router on your machine;
only applications configured to use its local proxies or tunnels send
traffic through it.

The project is a fork of [i2pd](https://github.com/PurpleI2P/i2pd). The
binary, service and data-path names keep the traditional `i2pd` spelling for
compatibility with existing installations. The desktop router and terminal
client do not require a JVM.

**Start here:** [Getting started](docs/user-guide/getting-started.md) ·
[Installation](docs/user-guide/install.md) · [Supported platforms](#supported-platforms) ·
[Terminal interface](docs/user-guide/terminal-interface.md) ·
[Android](docs/user-guide/android.md) · [Documentation](docs/index.md) ·
[Design and branding](docs/design/BRAND-GUIDELINES.md)

Read the short guides in [Español](docs/es/README.md),
[Русский](docs/ru/README.md) and [简体中文](docs/zh-Hans/README.md).

## Features

- Native I2P router with NTCP2 and SSU2 transports, I2NP message routing,
  tunnel building, netDb and signed reseeding. Post-quantum transport modes
  are available when the selected cryptographic provider supports them.
- Local application interfaces for HTTP proxying (`127.0.0.1:4444`), SOCKS5
  (`127.0.0.1:4447`), SAM, and optional I2CP, BOB and I2PControl services.
- Native terminal interface (`i2pd-tui`) over a local socket or named pipe.
  The former HTTP administrative console has been removed.
- Native BitTorrent over I2P with I2P trackers, DHT and peer exchange, a
  terminal transfer console and an optional loopback JSON-RPC endpoint.
- Optional privilege-separation workers and platform sandboxing where
  supported. The router core still retains network, storage and key
  authority; review the [security documentation](docs/security/README.md)
  before deployment.
- Android application with a foreground router service, local client
  services, torrents and Storage Access Framework (SAF) storage.
- Desktop and Android interfaces in English, Spanish, Russian and Simplified
  Chinese.
- The 4.3.0 release adds optional native Unix mail (`i2pd-mail`) and IRC
  (`i2pd-irc`) clients, expanded terminal workspace features, Android
  mail/IRC screens and static launcher shortcuts, and a refreshed branding
  and accessibility system (high-contrast/OLED tokens, contrast variants,
  semantic icons and localized metadata). Optional clients are opt-in build
  profiles; check package contents for the components you need. Optional
  Windows mail/IRC source paths are source-reviewed only and are not
  included by the Windows release helper. Visual and device rendering
  checks remain pending manual validation.
- The 4.3.1 maintenance candidate updates the visible product display name
  to `OpenI2Pd` across human-readable interfaces and documentation while
  preserving lowercase technical identifiers. It is in release preparation
  and is not yet published or validated.

## Supported Platforms

| Platform | Status and installation path |
|---|---|
| Linux | Published Debian/Devuan/Ubuntu, Fedora RPM and Arch/Artix packages or source builds; the Linux Homebrew tap builds from source. Fedora Atomic/bootc images are supported through the RPM layout. Local Gentoo, Nix/NixOS and GNU Guix recipes are experimental templates. |
| OpenBSD amd64 | Published 4.3.0 archive for OpenBSD 8.0, source builds and local rc.d/sandbox files. The port template is a local template and is not published or validated. |
| Windows x86-64 | Published 4.3.0 ZIP for Windows 10 or newer. The router and TUI use a local named pipe. Optional Windows mail/IRC clients are source-only and not release artifacts. |
| Android arm64-v8a | Published 4.3.0 signed APK for Android 10 or later. Application ID: `dev.uhden.i2pd`. |
| Docker | Build a local image from [`contrib/docker/Dockerfile`](contrib/docker/Dockerfile). |

macOS, FreeBSD, NetBSD and Solaris are **not supported release platforms**;
FreeBSD, NetBSD and macOS have experimental source-build notes only. ReactOS
is an experimental source boundary and FreeDOS is blocked. See the
[installation guide](docs/user-guide/install.md) and
[compatibility matrix](docs/packaging/COMPATIBILITY.md).

## Installation

The latest published stable release is **4.3.0**. Download it from the
[4.3.0 release page](https://github.com/daviduhden/openi2pd/releases/tag/v4.3.0),
choose the asset matching your operating system and CPU, and verify it
against `SHA256SUMS` and `SHA512SUMS` before installing. On Android, also
verify the signing certificate of the APK. Manual visual, PE-resource/
installer and device-only Android migration/shortcut/theme checks remain
pending and are not claimed by the published artifacts.

The [installation guide](docs/user-guide/install.md) distinguishes published
packages, local source builds and experimental recipes. Review the
[4.3.0 release notes](docs/releases/4.3.0.md) including the
[upgrade steps from 4.2.0](docs/releases/4.3.0.md#upgrading-from-420)
before upgrading; 4.2.0 checksums must not be used for 4.3.0 files.

The next maintenance release, **4.3.1**, is in release preparation. No
`v4.3.1` tag, published asset or fresh validation result exists yet; see the
[pending 4.3.1 release notes](docs/releases/4.3.1.md) for its candidate
scope.

## Quick Start

On a Linux host with the packaged systemd service installed:

```sh
sudo systemctl start i2pd
systemctl status i2pd
sudo -u i2pd i2pd-tui --service
```

An active service confirms that the process started, not that the router is
ready for traffic. Watch peer and tunnel counts in the
[terminal interface](docs/user-guide/terminal-interface.md); first startup
can take several minutes. Closing the terminal leaves the router running.
Stop the service with `sudo systemctl stop i2pd`.

For a personal foreground instance, run `i2pd --foreground --log=stdout` in
one terminal and `i2pd-tui` in another terminal under the same account. Use
`i2pd --version` and `i2pd --help` to check the installed binaries.

To browse an I2P site, set the HTTP proxy in a separate browser profile to
`127.0.0.1:4444`. For SOCKS5 applications, use `127.0.0.1:4447` and send
hostnames to the proxy. Keep these listeners local. If a site does not load,
[check connectivity](docs/user-guide/troubleshooting.md) before changing
settings. See [getting started](docs/user-guide/getting-started.md) for
other platforms and the [user guide](docs/user-guide/README.md) for
task-oriented instructions.

## Configuration

The router reads `i2pd.conf` from its data directory (or the path selected
with `--conf`). Settings use one `key = value` per line, with optional
sections:

```ini
[httpproxy]
address = 127.0.0.1
port = 4444
```

Command-line options override file settings. Restart the router after
changing the main configuration file; tunnel-only changes can be reloaded
with the service manager's reload action or `SIGHUP`. Individual client and
server tunnels are defined in `tunnels.conf`. See the
[configuration reference](docs/user-guide/configuration.md),
[tunnel configuration](docs/user-guide/tunnels.md) and
[sample configuration](contrib/i2pd.conf).

## Terminal Interface

`i2pd-tui` is a separate interactive client that connects to the running
router over a local IPC channel: a mode `0600` Unix socket or a local
Windows named pipe. Run it as the same account as the router, or with
`--service` for the standard packaged service layout. It provides status,
peers, tunnels, netDb, destinations, services, logs, settings and torrent
controls. Closing the client leaves the router running.

The 4.3.0 release adds non-interactive `--query`, `--apply`, `--json` and
`--watch-progress` modes. Use `i2pd-tui --help` to see which options your
installed build supports. See the
[terminal interface guide](docs/user-guide/terminal-interface.md),
[terminal handbook](docs/user-guide/tui/README.md) and
[command-line reference](docs/user-guide/command-line.md).

## Android

The published 4.3.0 APK is signed for `arm64-v8a`, supports Android 10 or
later, and uses application ID `dev.uhden.i2pd` with version code `4030003`.
The 4.3.1 candidate targets version code `4030103` (base `4030100`) and is
not yet published. Updates must use the same package ID, production signing
identity and a newer version code. The app runs a foreground router service,
provides local client services and torrents, and uses SAF grants for
user-selected storage.

The 4.3.0 interface uses Material 3 Expressive Views, adds static launcher
shortcuts and high-contrast/OLED appearance options, defaults new router
data to app-internal storage with one-time validated legacy migration, and
can include optional mail and IRC screens. Device-only migration, shortcut,
theme and accessibility rendering checks remain pending. Check the
[Android guide](docs/user-guide/android.md) and
[installation and update steps](docs/user-guide/android/setup.md) before
installing or upgrading.

## BitTorrent over I2P

The native BitTorrent engine exchanges peer traffic, tracker requests and
discovery messages inside I2P. Ordinary Internet trackers, magnets or DHT
nodes cannot supply peers. Configure a `torrents` tunnel in `tunnels.conf`
(or use the Android torrent screen), then open the Torrents view in
`i2pd-tui` with `4`. An optional Transmission-compatible JSON-RPC endpoint
is loopback-only and disabled by default. Java I2PSnark interoperability
requires separate transfer, discovery and metadata checks. See
[sharing files over I2P](docs/user-guide/torrents.md).

## Compatibility

OpenI2Pd targets interoperability with I2P Java 2.14.1. Compatibility is
tracked per feature and protocol; complete two-way parity or live
mixed-router coverage is not claimed. For new tunnels connecting to Java
2.14.1 Streaming, use the default 256-byte destination encryption key field
(`cryptotype=0`); Java's Streaming signature check fails with a 32-byte
type-4 identity key. Existing keys and destinations should be preserved.
See [feature parity](docs/compatibility/feature-parity.md),
[Java interoperability](docs/compatibility/interoperability.md),
[known differences](docs/interoperability/known-differences.md) and
[I2PSnark compatibility](docs/torrent/snark-compatibility.md).

## Documentation

- [Documentation home](docs/index.md)
- [User guide](docs/user-guide/README.md) and
  [FAQ](docs/user-guide/FAQ.md)
- [Glossary](docs/glossary.md)
- [Administration](docs/administration/README.md) and
  [service management](docs/service-management.md)
- [Security documentation](docs/security/README.md)
- [Development guide](docs/development/README.md) and
  [architecture overview](docs/architecture.md)
- [Packaging guides](docs/packaging/README.md)
- [Language settings](docs/i18n.md)
- [Brand guidelines](docs/design/BRAND-GUIDELINES.md),
  [design system](docs/design/DESIGN-SYSTEM.md),
  [iconography](docs/design/ICONOGRAPHY.md) and
  [social preview](docs/design/SOCIAL-PREVIEW.md)

If your installation omits the manuals, browse the
[online documentation](https://github.com/daviduhden/openi2pd/tree/main/docs).

## Building from Source

Install the [build dependencies](docs/dependencies.md). The build requires
CMake 3.24 or newer, Ninja, a C++23 compiler (GCC 13+, Clang 17+ or MSVC
19.35+), Boost, OpenSSL 3.0.2+ or LibreSSL 4.0+, zlib, and optional
MiniUPnPc and ncursesw. The CMake source directory is `build/`; use a
separate output directory for each toolchain or sanitizer configuration.

```sh
cmake -S build -B out/native -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build out/native
ctest --test-dir out/native --output-on-failure
```

A POSIX `make` front-end delegates to the same CMake graph. See the
[build and test guide](docs/development/README.md),
[CMake and POSIX Make reference](docs/build-system.md) and platform build
guides for Windows, OpenBSD and Android.

## Contributing

Contributions are welcome. Read [CONTRIBUTING.md](CONTRIBUTING.md) for
build and test commands, component boundaries, code conventions, review
expectations, licensing and AI-assistance disclosure. Discuss new
dependencies, protocol changes and storage migrations before submitting a
patch. Current priorities are described in [ROADMAP.md](ROADMAP.md). Use
[GitHub issues](https://github.com/daviduhden/openi2pd/issues) for ordinary
bugs and feature proposals.

## Security

Report suspected vulnerabilities privately through
[GitHub Private Vulnerability Reporting](https://github.com/daviduhden/openi2pd/security/advisories/new).
Do not include private keys, credentials, live peer identities or unsanitized
logs in public issues or reports. See [SECURITY.md](SECURITY.md) for the
supported-version policy, disclosure process and deployment guidance, and
[the security documentation](docs/security/README.md) for threat model and
sandbox details.

## License

OpenI2Pd is a fork of [i2pd](https://github.com/PurpleI2P/i2pd) distributed
under the [BSD 3-Clause license](LICENSE). Documentation and imported tools
retain their own license notices. See [NOTICE](NOTICE) for upstream credits
and third-party terms.

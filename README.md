<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd

![openi2pd](assets/branding/logo-horizontal.svg)

openi2pd is an independent C++ router for [I2P](https://i2p.net/), a network
where applications communicate through encrypted tunnels. Run it to visit
I2P sites, publish a service or share files inside I2P. Starting the router
does not redirect all traffic from your device.

## Installation

[Download the stable release, 4.2.0](https://github.com/daviduhden/openi2pd/releases/tag/v4.2.0).
Match the asset to your operating system and CPU, then verify its checksum
before installing. The [installation guide](docs/user-guide/install.md)
distinguishes published packages, source builds and experimental recipes.

The project maintains Linux, OpenBSD, Windows and Android builds.
[FreeBSD](docs/packaging/FREEBSD.md) and [macOS](docs/packaging/MACOS.md)
have separate portability notes. Review the
[4.2.0 upgrade instructions](docs/releases/4.2.0.md) before updating.

## Quick start

On a Linux machine with the packaged systemd service installed, run

```sh
sudo systemctl start i2pd
systemctl status i2pd
sudo -u i2pd i2pd-tui --service
```

Look for an active service, then watch the peer and tunnel counts in the
[terminal interface](docs/user-guide/terminal-interface.md). First startup
can take several minutes. Closing the terminal leaves the router running.
Stop it with `sudo systemctl stop i2pd`.

Configure a separate browser profile to use the HTTP proxy at
`127.0.0.1:4444` for I2P sites. Keep proxy and control listeners local.
See [getting started](docs/user-guide/getting-started.md) for other
platforms and the [configuration reference](docs/user-guide/configuration.md)
for changing defaults.

## What you can do

- [Connect applications and publish services](docs/user-guide/services.md)
  through HTTP, SOCKS, SAM or a dedicated tunnel.
- [Manage BitTorrent transfers](docs/user-guide/torrents.md) using the
  built-in I2P-only client.
- [Run the Android app](docs/user-guide/android.md) with a foreground
  service and storage you select.
- [Administer a router](docs/administration/README.md) with native
  tools. The desktop router requires neither Java nor a browser console.

See the [documentation](docs/index.md), [language options](docs/i18n.md),
[Java compatibility limits](docs/INTEROPERABILITY.md) and
[troubleshooting guide](docs/user-guide/troubleshooting.md).

## Building and contributing

With the [build dependencies](docs/dependencies.md) installed, a Unix
build uses CMake and Ninja.

```sh
cmake -S build -B out -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out
```

Read [Contributing](https://github.com/daviduhden/openi2pd/blob/main/CONTRIBUTING.md) for platform guides, tests and review.
Use [GitHub issues](https://github.com/daviduhden/openi2pd/issues) for
ordinary bugs. Report vulnerabilities [privately](https://github.com/daviduhden/openi2pd/blob/main/SECURITY.md).

## License

openi2pd is a fork of [i2pd](https://github.com/PurpleI2P/i2pd) under
the [BSD 3-Clause license](LICENSE). See [NOTICE](NOTICE) for upstream
credits and third-party terms.

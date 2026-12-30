<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd

![openi2pd](assets/branding/logo-horizontal.svg)

openi2pd connects applications to [I2P](https://i2p.net/), a network
where routers carry messages through encrypted tunnels. You can browse
I2P sites, publish a service or share files with other I2P users.
Only applications configured to use the router send traffic through it.

Start with [your first connection](docs/user-guide/getting-started.md)
or read the short guide in [Español](docs/es/README.md),
[Русский](docs/ru/README.md) or [简体中文](docs/zh-Hans/README.md).

If your package omits the manuals, use the [online documentation](https://github.com/daviduhden/openi2pd/tree/main/docs).

## Installation

[Download the stable release, 4.2.0](https://github.com/daviduhden/openi2pd/releases/tag/v4.2.0).
Match the asset to your operating system and CPU, then verify its checksum
before installing. The [installation guide](docs/user-guide/install.md)
distinguishes published packages, source builds and experimental recipes.

| Platform | Choose a 4.2.0 download |
|---|---|
| Linux x86-64 | Match the DEB, RPM or Pacman package to your distribution. Install the TUI package separately. |
| OpenBSD amd64 | Use the OpenBSD archive. The ports template has a separate installation procedure. |
| Windows x86-64 | Extract the ZIP and run `i2pd.exe` and `i2pd-tui.exe` under the same account. |
| Android arm64 | Install the signed APK. Check the [Android guide](docs/user-guide/android.md) before updating. |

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

To visit an I2P site, set the HTTP proxy in a separate browser profile
to `127.0.0.1:4444`. For SOCKS5 applications, use `127.0.0.1:4447` and
send hostnames to the proxy. Keep these listeners local. If a site
doesn't load, [check connectivity](docs/user-guide/troubleshooting.md)
before changing your settings.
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
- Use the optional desktop [mail](docs/user-guide/mail/terminal.md) and
  [IRC](docs/user-guide/irc/README.md) clients over dedicated I2P
  tunnels; the development tree also contains statically reviewed native
  [Windows mail](docs/user-guide/mail/windows.md) and
  [Windows IRC](docs/user-guide/irc/windows.md) source paths. The
  development tree offers optional
  [OpenPGP for mail](docs/user-guide/mail/openpgp.md) and
  [OTR for private IRC messages](docs/user-guide/irc/README.md#protect-private-messages).
- Check the [Windows platform](docs/platforms/windows.md) and
  [component compatibility](docs/platforms/compatibility.md) pages for
  experimental ReactOS and blocked FreeDOS statuses.
- [Administer a router](docs/administration/README.md) with native
  tools. The desktop router runs natively in C++23 without a JVM.

For applications written for I2P Java, check the
[protocol differences](docs/interoperability/known-differences.md)
before moving a destination or changing its keys.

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

See the [build and test guide](docs/development/README.md) and
[contribution process](https://github.com/daviduhden/openi2pd/blob/main/CONTRIBUTING.md).

## Help and security

Use [GitHub issues](https://github.com/daviduhden/openi2pd/issues) for
ordinary bugs. Report vulnerabilities [privately](https://github.com/daviduhden/openi2pd/blob/main/SECURITY.md).

## License

openi2pd is a fork of [i2pd](https://github.com/PurpleI2P/i2pd) under
the [BSD 3-Clause license](LICENSE). See [NOTICE](NOTICE) for upstream
credits and third-party terms.

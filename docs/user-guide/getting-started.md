<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Start your first I2P router

English · [Español](../es/README.md) · [Русский](../ru/README.md) · [简体中文](../zh-Hans/README.md)

I2P connects applications to destinations inside an overlay network.
OpenI2Pd runs the router on your machine. Each application chooses how to
use it; starting the router alone leaves your browser and system routes
unchanged. The router binary, service and data paths retain the `i2pd` name
for compatibility with existing installations.

## Before you start

Use the [installation guide](install.md) to choose a published package for
your system or build from source. Check the project name and release in the
package description: distribution packages named `i2pd` may point at the
upstream PurpleI2P project and are not automatically an update path for this
fork. Install the terminal client (`i2pd-tui`) too if your package splits it
out. Android users can go straight to [the app guide](android.md).

You need a working Internet connection, an accurate clock and private,
writable storage. Bootstrap also needs the packaged trust certificates.
Use one router per data directory, and keep an existing service stopped
before testing the same configuration in the foreground.

## Start one instance

For a personal installation on Linux or OpenBSD with the executables on
your search path, open a terminal and run:

```sh
i2pd --version
i2pd --foreground --log=stdout
```

The first command prints the router, Boost and TLS library versions. The
second keeps the terminal open and shows startup messages. Open another
terminal under the same account and run `i2pd-tui`. A foreground Unix router
accepts Ctrl+C (`SIGINT`) for a graceful stop: it stops accepting new transit
tunnels and drains existing ones for up to ten minutes. A second `SIGINT`
ends the drain; `SIGTERM` requests a prompt ordered shutdown.

For a packaged service, use the row for your service manager instead. Run the
console as the service account only if you administer that account.

| System | Start | Inspect | Stop |
|---|---|---|---|
| Linux with systemd | `sudo systemctl start i2pd.service` | `systemctl status i2pd.service`, then `sudo -u i2pd i2pd-tui --service` | `sudo systemctl stop i2pd.service` |
| OpenBSD with the project rc.d script | `doas rcctl enable i2pd` once, then `doas rcctl start i2pd` | `doas rcctl check i2pd`, then `doas -u _i2pd i2pd-tui --service` | `doas rcctl stop i2pd` |

Enabling the OpenBSD service also starts it at boot. Use
`doas rcctl disable i2pd` to undo that choice. For other managers, see
[service management](../service-management.md) and
[administration](../administration/README.md). Check the platform limits for
[FreeBSD](../packaging/FREEBSD.md), [NetBSD](../packaging/NETBSD.md) and
[macOS](../packaging/MACOS.md) before choosing an experimental system.

On Windows, start `i2pd.exe` interactively and launch `i2pd-tui.exe` under the
same account. The two programs communicate over a local named pipe. Use
**Status → s** to request a graceful stop; the Windows client accepts `s`
in the Status view. For a registered service, start and stop it through
Windows Services. A console running under another account may be denied
access; see [Windows console access](../TUI-WINDOWS.md).

## Check connectivity and connect an application

1. In the [terminal interface](terminal-interface.md), press `1` for Status.
   A new router may first download signed peer records, a process called
   reseeding. Starting the service only confirms that its process started,
   not that the router is ready for traffic.
2. Check `0` for connections, `3` for tunnels and `6` for logs. Wait for
   peers and usable tunnels before trying a destination.
3. In a separate browser profile, set the HTTP proxy to `127.0.0.1`, port
   `4444`. Open a trusted HTTP address ending in `.i2p`. A page from the
   destination confirms that the application used a working route; one
   unavailable site says little about other destinations. Some sites use
   b32 or b33 addresses.
4. Restore the browser's previous proxy settings when finished. Press `F10`
   (or `q` outside transfer details) to leave the console. Stop the router
   separately using the method above; closing the client leaves the daemon
   running.

For other applications, use the SOCKS5 proxy at `127.0.0.1:4447` and send
hostnames to the proxy, or choose SAM at `127.0.0.1:7656`. Keep these
listeners on loopback. See [proxies, names and tunnels](services.md) for
other applications, [command-line status](command-line.md) for scripts,
[native torrents](torrents.md) for file sharing and
[troubleshooting](troubleshooting.md) for connection errors. Use
`i2pd --help` and `i2pd-tui --help` for the options supported by your
installed binaries.

The latest published stable release is 4.3.0. Manual visual,
PE-resource/installer and device-only Android checks remain pending; see the
[4.3.0 release notes](../releases/4.3.0.md). The next maintenance release,
4.3.1, is in preparation and is not yet published or validated; see the
[pending 4.3.1 release notes](../releases/4.3.1.md). Check
[installation](install.md) and the [FAQ](FAQ.md) for version and package
details.

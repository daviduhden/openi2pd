<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# User guide

Choose a task below. For a quick first connection, start with
[getting started](getting-started.md). Detailed release status and
compatibility notes live in the [documentation index](../index.md).

## Install and start

| Task | Guide |
|---|---|
| Choose a release package or build from source | [Installing OpenI2Pd](install.md) |
| Start, inspect and stop the router | [Running OpenI2Pd](run.md) |
| Follow a first connection step by step | [Getting started](getting-started.md) |
| Manage a system service | [Service management](../service-management.md) and [administration](../administration/README.md) |
| Install and use the Android app | [Android guide](android.md) and [install/update steps](android/setup.md) |

The latest published stable release is **4.3.0**. Features such as optional
mail/IRC clients, non-interactive TUI commands and the
branding/accessibility refresh should be checked against the binaries and
package contents you actually installed. Manual visual, launcher, theme and
Android storage-migration checks remain pending. The next maintenance
release, 4.3.1, is in preparation and is not yet published or validated;
see the [pending 4.3.1 release notes](../releases/4.3.1.md).

## Connect applications and configure the router

| Task | Guide |
|---|---|
| Change router settings | [Configuration reference](configuration.md) |
| Configure client and server tunnels | [Tunnel configuration](tunnels.md) |
| Set up HTTP/SOCKS proxies, SAM, names and services | [Connect applications and publish services](services.md) |
| Generate browser proxy auto-configuration | [Browser PAC](proxy-pac.md) |
| Configure a router family | [Family](family.md) |
| Control the router language | [Language settings](../i18n.md) |
| Read status or submit one change from a script | [Single commands and JSON](command-line.md) |

Default desktop application endpoints are the HTTP proxy at
`127.0.0.1:4444`, SOCKS5 at `127.0.0.1:4447` and SAM at
`127.0.0.1:7656`. Keep these listeners on loopback unless you have a
separate protected access plan. Check the active configuration before
assuming a listener is enabled.

## Terminal interface

| Task | Guide |
|---|---|
| Use the console and find views | [Terminal interface](terminal-interface.md) |
| Learn shortcuts, navigation and commands | [Terminal handbook](tui/README.md) |
| Connect the client to a personal or service router | [Connect to the router](tui/getting-started.md) |
| Customize keys, themes and layout | [Customization](tui/customization.md) and [themes](tui/themes.md) |
| Use accessibility and privacy features | [Accessibility](tui/accessibility.md) |
| Recover from a console connection problem | [TUI troubleshooting](tui/troubleshooting.md) and [terminal support](tui/terminal-compatibility.md) |

The archived HTTP administrative console at port 7070 no longer exists.
`i2pd-tui` is a separate interactive client and is not a service.

## Share files with BitTorrent over I2P

| Task | Guide |
|---|---|
| Configure a torrent session and manage transfers | [Share files over I2P](torrents.md) |
| Use the native torrent console | [Torrent console](../torrent/tui.md) |
| Review local torrent state and storage | [Local state](../torrent/local-state.md) and [storage worker](../torrent/storage-worker.md) |
| Compare with Java I2PSnark | [I2PSnark compatibility](../torrent/snark-compatibility.md) |
| Configure optional loopback JSON-RPC | [Torrents JSON-RPC](../tutorials/Filesharing/built-in-torrent/torrents-rpc.md) |

The native engine uses I2P peers, trackers and I2P-only discovery. Ordinary
Internet trackers, DHT nodes and magnets cannot supply peers.

## Mail and chat

`i2pd-mail` and `i2pd-irc` are optional native clients built separately from
the router (`I2PD_BUILD_MAIL=ON`, `I2PD_BUILD_IRC=ON`). The default packages
and the older 4.2.0 release do not include them; 4.3.0 package profiles can
build them explicitly. Check `i2pd-mail --help` and `i2pd-irc --help` when
installed.

| Task | Guide |
|---|---|
| Mail overview and protocol boundaries | [Mail over I2P](mail/README.md) |
| Use terminal mail, drafts and attachments | [Terminal mail](mail/terminal.md) |
| Enable optional OpenPGP/PGP-MIME | [OpenPGP mail](mail/openpgp.md) |
| Use Windows mail source builds | [Windows mail](mail/windows.md) |
| Use Android mail | [Android mail](mail/android.md) |
| IRC channels, private messages and OTR | [Chat over I2P](irc/README.md) |
| Configure OTR trust and policies | [OTR for private IRC](irc/otr.md) |
| Use Windows IRC source builds | [Windows IRC](irc/windows.md) |
| Use Android IRC | [IRC on Android](irc/android.md) |

Windows native mail/IRC paths are source-reviewed only, are not staged by the
Windows release helper and require manual Windows validation. Android mail
and IRC screens are part of the published 4.3.0 release.

## Android

| Task | Guide |
|---|---|
| Overview and first start | [Run OpenI2Pd on Android](android.md) |
| Install, verify and update | [Install and permissions](android/setup.md) |
| Manage router status and connections | [Router and services](android/router.md) |
| Import, verify and share torrents | [Transfers and storage](android/transfers.md) |
| Back up, troubleshoot and change accessibility | [Privacy, backup and troubleshooting](android/recovery.md) |

## Diagnose and learn

| Task | Guide |
|---|---|
| Fix connection, startup and transfer problems | [Troubleshooting](troubleshooting.md) |
| Find quick answers | [FAQ](FAQ.md) |
| Look up I2P and OpenI2Pd terms | [Glossary](../glossary.md) |
| Review configuration and security advice | [Security documentation](../security/README.md) and [security configuration](../security/configuration.md) |
| Report a bug or request a feature | [Issue tracker](https://github.com/daviduhden/openi2pd/issues) |
| Report a vulnerability privately | [Security policy](https://github.com/daviduhden/openi2pd/blob/main/SECURITY.md) and [private advisory form](https://github.com/daviduhden/openi2pd/security/advisories/new) |

## Administration and development

| Task | Guide |
|---|---|
| Operate, back up and rotate logs for a service | [Administration](../administration/README.md) |
| Compare supported service managers | [Service management](../service-management.md) |
| Review process roles and sandbox limits | [Privilege separation](../security/privilege-separation.md) and [process capabilities](../security/process-capabilities.md) |
| Build or modify OpenI2Pd | [Development guide](../development/README.md) and [contributing](https://github.com/daviduhden/openi2pd/blob/main/CONTRIBUTING.md) |
| Integrate an application or library | [Developer guide](../developer-guide/README.md) |
| Check Java compatibility | [Features and Java equivalents](../compatibility/feature-parity.md) and [interoperability](../compatibility/interoperability.md) |
| Package a distribution | [Packaging overview](../packaging/README.md) and [compatibility matrix](../packaging/COMPATIBILITY.md) |

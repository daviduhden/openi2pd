<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# OpenI2Pd

![OpenI2Pd logo](assets/branding/logo-horizontal.svg){: .brand-lockup }

OpenI2Pd is a native C++23 I2P router for applications that use the I2P
network. It runs on your machine and only routes traffic for applications
configured to use its local proxies or tunnels. Start with
[your first connection](user-guide/getting-started.md), or choose a short
guide in [Español](es/README.md), [Русский](ru/README.md) or
[简体中文](zh-Hans/README.md). See [language settings](i18n.md).

| I want to… | Start here |
|---|---|
| Install and run the router | [Choose a platform](user-guide/install.md) · [Run and stop](user-guide/run.md) · [User guide](user-guide/README.md) · [Android](user-guide/android.md) |
| Connect an application | [Proxies, tunnels and names](user-guide/services.md) · [Tunnels](user-guide/tunnels.md) · [Browser PAC](user-guide/proxy-pac.md) |
| Share files over I2P | [BitTorrent](user-guide/torrents.md) · [Torrent console](torrent/tui.md) |
| Read mail or chat | [Mail](user-guide/mail/README.md) · [IRC and private messaging](user-guide/irc/README.md) · [Android](user-guide/android.md) |
| Check platform portability | [Windows](platforms/windows.md) · [ReactOS](platforms/reactos.md) · [FreeDOS](platforms/freedos.md) · [Compatibility matrix](platforms/compatibility.md) |
| Understand the display | [Terminal interface](user-guide/terminal-interface.md) · [Terminal handbook](user-guide/tui/README.md) · [Glossary](glossary.md) |
| Diagnose a problem | [Troubleshooting](user-guide/troubleshooting.md) · [FAQ](user-guide/FAQ.md) · [Configuration](user-guide/configuration.md) |
| Operate a service | [Administration](administration/README.md) · [Service management](service-management.md) · [Privilege separation](security/privilege-separation.md) |
| Understand security | [Security overview](security/README.md) · [Threat model](security/threat-model.md) · [Process capabilities](security/process-capabilities.md) |
| Develop a client or patch | [Development](development/README.md) · [Architecture](architecture.md) · [Protocols](protocols/README.md) · [Contributing](https://github.com/daviduhden/openi2pd/blob/main/CONTRIBUTING.md) |
| Check Java compatibility | [Features](compatibility/feature-parity.md) · [Interoperability](compatibility/interoperability.md) · [Known differences](interoperability/known-differences.md) |
| Prepare a distribution | [Maintenance](maintainers/README.md) · [Packaging](packaging/COMPATIBILITY.md) · [Branding](branding/README.md) |
| Review visual identity | [Brand guidelines](design/BRAND-GUIDELINES.md) · [Design system](design/DESIGN-SYSTEM.md) · [Iconography](design/ICONOGRAPHY.md) · [Social preview](design/SOCIAL-PREVIEW.md) |

The latest published stable release is **4.3.0**. Read the
[4.3.0 release notes](releases/4.3.0.md) and
[upgrade steps from 4.2.0](releases/4.3.0.md#upgrading-from-420) before
upgrading. The next maintenance release, 4.3.1, is in preparation and is
not yet published or validated; see the
[4.3.1 release notes](releases/4.3.1.md) for its candidate scope. Optional
mail and IRC clients are opt-in build profiles, and
package contents vary; expanded terminal command modes, Android mail/IRC
screens and the branding/accessibility refresh should be checked against
the installed binaries and package contents. Manual visual,
PE-resource/installer and device-only Android checks remain pending.
Earlier release records remain available under
[release notes](releases/4.2.0.md) and repository history.

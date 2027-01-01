<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Roadmap

The [changelog](CHANGELOG.md) covers delivered changes. These priorities
describe planned work without promising a release date. The latest published
stable release is 4.3.0; the 4.3.1 development tree is a maintenance release
candidate in preparation, pending final validation and publication.

## I2P compatibility

Continue testing the native router against the pinned I2P Java 2.14.1 target
in both directions, with separate coverage for each sender and receiver.
Priorities include transport negotiation and proxy/relay roles, tunnel
renewal, encrypted and blinded destination lookups, client delivery
(SAM, I2CP, Streaming and datagrams), netDb and floodfill behavior, and
isolated mixed networks. Keep [known differences](docs/interoperability/known-differences.md)
and the [feature comparison](docs/compatibility/feature-parity.md) current.

Historical 4.2.0 mixed-router checks cover selected client and tunnel
exchanges only; they do not establish complete Java parity or validate the
current tree. The tightened Java SOCKS negative probe and fixtures for the
2.14.1 target still require fresh comparison. New tunnels to Java 2.14.1
Streaming should keep the default 256-byte destination encryption key field
(`cryptotype=0`) until the identity-key behavior is fully reconciled.

## Reliability, recovery and upgrades

Improve recovery from interrupted storage writes and worker exits. Preserve
existing router identities, destination keys, configuration, address-book
changes and paused torrent data across upgrades and restores. Continue
work on:

- startup locking, exclusive data-directory ownership and ordered shutdown;
- blinded destination renewal across clock changes and device suspension;
- SSU2 session and timer retirement after restarts or control-channel loss;
- tunnel reload limits, rejected configuration handling and provider
  failures that fail closed;
- Linux package-managed upgrades, Windows installer/service behavior and
  Android interrupted-installation, permission and SAF recovery;
- cancellation and bounded work under stalled storage providers.

## Platform support and isolation

Keep Linux, OpenBSD, Windows and Android as the supported release platforms
and describe unsupported or experimental targets accurately.

- **Linux and OpenBSD:** preserve the native service definitions, AppArmor
  and SELinux policy documentation, OpenBSD `pledge`/`unveil` and LibreSSL
  support, and build hardening. Extend package-managed service and upgrade
  checks across the supported init systems.
- **Windows:** maintain the fail-closed platform capability matrix, local
  IPC and private-storage boundaries. Validate optional native mail/IRC and
  provider paths before they can become release artifacts; keep ReactOS
  experimental and FreeDOS/remote-client builds blocked or fail-closed.
- **Android:** keep Java 25, adaptive Material 3 Expressive Views and the
  existing application ID and production signing identity. Improve storage
  provider coverage, recovery, accessibility and consistency with the
  desktop interface.
- **Experimental ports:** qualify FreeBSD, NetBSD and macOS source builds
  separately before making any packaging or support claim. Continue
  reproducible-build and package provenance work where practical.

Privilege separation remains opt-in and platform-dependent. Extend typed
local controls and reduce the router core's direct network and filesystem
authority as platform isolation becomes available, while keeping the
current core authority and residual risks documented.

## Applications and BitTorrent

The optional [mail](docs/user-guide/mail/README.md) and
[IRC](docs/user-guide/irc/README.md) clients progress independently of the
router. Priorities include independent peer testing, safe recovery of saved
drafts and a separate delivery check before resubmission, independent
OpenPGP/PGP-MIME peers, private conversation identity changes and Android
session recovery. Keep the optional providers disabled unless explicitly
built and selected.

The native BitTorrent client remains I2P-only. Continue exercising metadata
and file exchange with Java I2PSnark across restarts, tracker and DHT
behavior, private swarm restrictions, local-state recovery, optional
loopback JSON-RPC compatibility and storage isolation. A local import or
fixture agreement does not establish a successful end-to-end transfer.

## Administration, accessibility and documentation

Improve the terminal and Android administration experience, keyboard
profiles, search and filtering, privacy controls and accessibility. Keep the
four interface languages (English, Spanish, Russian and Simplified Chinese)
consistent across the TUI, Android, tools and documentation. Keep public
guides and compatibility pages current with implemented options, security
boundaries and package status. The 4.3.0 release added canonical
high-contrast/OLED tokens, contrast/semantic icon variants, TUI theme and
`NO_COLOR` handling, Android static shortcuts and localized AppStream
metadata; their manual visual, rendering, launcher and device checks
remain pending and are not established by static validators. The 4.3.1
maintenance candidate updates the visible product display name to
`OpenI2Pd` across human-readable interfaces and current documentation while
preserving lowercase technical identifiers; validation and publication
remain pending.

## Distribution

Maintain the shared Debian-family, Fedora/RPM, Arch/Artix, OpenBSD, Linux
Homebrew and experimental local recipes. Every distribution path should
distinguish published artifacts from local recipes and untested targets.
The 4.3.0 release added localized AppStream metadata with the TUI component
and static-package `ca-certificates`/`logrotate` recommendations without
optional client provider dependencies; packaging, AppStream and desktop
validation remain pending. Follow the
[packaging compatibility matrix](docs/packaging/COMPATIBILITY.md), the
[4.3.0 release notes](docs/releases/4.3.0.md) for the published baseline and
the [4.3.1 release notes](docs/releases/4.3.1.md) for candidate status.

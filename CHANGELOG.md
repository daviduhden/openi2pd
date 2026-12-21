<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Changelog.
-->

# Changelog

## 4.0.0 — 2026-12-21

The first stable release under the openi2pd name. See the
[release notes](RELEASE.md) for installation, checksum verification,
requirements and known limitations, and the
[readiness register](docs/release/4.0.0-readiness.md) for validation
evidence and scope limits. The historical upstream and fork chronology
remains in [ChangeLog](ChangeLog).

### Router, transports and protocols

- C++23 native router with CMake/Ninja primary build and a POSIX Make
  front-end; no GNU Make requirement for the native build.
- NTCP2 and SSU2 over IPv4/IPv6, IPv6 path handling, hardened handshake
  bounds, PeerTest and relay validation, ACK/retransmission state,
  bounded fragment reassembly, and provider-capability gating for hybrid
  post-quantum modes (ML-KEM) with fail-closed X25519/Ed25519 probes.
- netDb cache and maintenance bounds, role-aware LeaseSet limits, atomic
  RouterInfo/profile persistence, bounded lookup budgets, signed SU3
  reseeding with trust-anchor validity checks, and address-book/subscription
  hardening including signed Proposal 112 entries in the explicit review
  queue.
- SAM 3.2/3.3, I2CP, Streaming and Datagram1/2/3 support with bounded
  framing, authentication/TLS/LISTEN_PROTOCOL/direction handling and
  compressed-input limits.
- Local HTTP and SOCKS proxies with HTTP Basic/Digest and SOCKS5
  authentication, clearnet target refusal, response-header stripping and
  bounded handshake/response deadlines; server-tunnel filtering,
  per-tunnel administration and non-blocking reseed.
- Bounded typed administration over local IPC for TUI and Android, with
  no browser administration console and no generic configuration writer.

### Process isolation and persistence

- Data-directory lock reserved before key creation; atomic no-follow
  persistence and startup/restart validation of identities and transport
  keys.
- Optional Linux logging, storage/data/torrent, direct SSU2/NTCP2,
  router-signer and reseed-verifier workers with Landlock, seccomp,
  capability and namespace controls; supervised log worker restart
  budgets.
- OpenBSD pledge/unveil worker policies with pre-created workers and
  inherited descriptors; Windows supervised local Named Pipe workers with
  token/Job Object restrictions; Android separate same-UID router,
  torrent-storage and SU3-verifier processes. These boundaries are not a
  claim of global privilege separation.

### TUI, I2PSnark and Android

- Native ncursesw POSIX TUI and Windows console/VT TUI using the local
  typed endpoint; no HTTP admin console.
- Native C++23 I2PSnark with torrent creation, magnets, tracker tiers,
  priorities, verification/resume, I2P-only DHT/PEX, optional
  comments/ratings and local moderation, plus delegated storage and
  Android SAF payload access.
- Android Java 25/Material 3 Views application with JNI, Binder/AIDL,
  SAF, bounded SAF provider recovery, four localized UI catalogs and
  production signing through the existing authorized release identity.

### Localization, tools and distribution

- English, Spanish, Russian and Simplified Chinese catalogs for native
  and Android UI with English fallback; Traditional Chinese falls back to
  English.
- Native tools, firewall renderer/router inspection, Perl `i2pdctl`, and
  CMake/Debian/RPM/OpenBSD/static/container/service packaging metadata.
- Release metadata and artifacts use product version 4.0.0 while keeping
  I2P protocol 0.9.70, network ID 2, IPC version 6 and persisted formats
  compatible. Release tags are immutable `vX.Y.Z` tags on `main`; no
  release branches are created.

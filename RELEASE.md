<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: openi2pd 4.0.0 release notes.
-->

# openi2pd 4.0.0

**First stable release under the openi2pd name.**

openi2pd 4.0.0 is a native C++23 implementation of the I2P router and
applications. It is developed from the i2pd codebase while preserving the
I2P wire protocol, anonymity properties, network identifier and existing
configuration and data paths. The first stable release is identified by
the immutable annotated tag `v4.0.0` on `main`; the router advertises I2P
`0.9.70` on network `2`.

The [release readiness register](docs/release/4.0.0-readiness.md) records
the manual CI evidence and remaining scope limits. Development continues
on `main`; future fixes are released under new immutable `vX.Y.Z` tags.

## What ships in 4.0.0

- **Native router core and transports.** NTCP2 and SSU2 over IPv4 and IPv6,
  peer discovery, netDb, RouterInfo and LeaseSet handling, encrypted I2NP
  and Garlic routing, tunnel building and pools, reseeding with SU3
  verification, and local HTTP and SOCKS proxies. Runtime provider probes
  fail closed when X25519 or Ed25519 is unavailable; optional ML-KEM
  provides hybrid post-quantum modes only when the selected OpenSSL or
  LibreSSL provider supports a real round trip.
- **Client protocols and services.** SAM 3.2/3.3, I2CP, Streaming,
  Datagram1/2/3, address book and subscriptions, BOB, I2PControl, NTP
  clock diagnostics, local HTTP Basic/Digest and SOCKS5 authentication,
  and bounded typed administration through IPC.
- **C++23 engineering.** CMake/Ninja primary build with a POSIX Make
  front-end, no GNU Make requirement for the native build, RAII ownership,
  spans/expected/optional/variant, chrono deadlines, bounded parsers and
  atomic no-follow persistence for private state and artifacts.
- **Optional process separation.** Linux supports opt-in logging,
  storage/data/torrent and restricted signer/reseed-verifier workers plus
  direct SSU2 and NTCP2 workers and Landlock/seccomp/capability controls.
  OpenBSD uses pledge/unveil with pre-created workers and inherited
  descriptors. Windows has supervised local Named Pipe workers with
  token/Job Object controls. Android uses separate same-UID processes for
  the router, torrent SAF storage and SU3 verification. This is not a
  declaration of global privilege separation; see the
  [capability documentation](docs/security/process-capabilities.md).
- **Native TUI.** A POSIX ncursesw client and a Windows console/VT client
  communicate over the local typed endpoint for status, netDb, tunnels,
  address book, services, logs, configuration and I2PSnark operations.
  There is no browser administration console.
- **Native I2PSnark.** Torrent creation, magnets, tracker tiers, file
  priorities, verification, resume, seeding, I2P-only DHT and PEX,
  comment/rating exchange with local moderation, and delegated storage
  workers and Android SAF payload access.
- **Android application.** Java 25 source and class-file target, Material
  Design 3 Views, SDK 37/minSdk 29, JNI, Binder/AIDL and Storage Access
  Framework support. The application ID is `dev.uhden.i2pd`; the Java
  namespace is `org.openi2pd.router`. Production APK signing uses the
  existing protected environment and certificate.
- **Internationalization.** English, Spanish, Russian and Simplified
  Chinese (`zh-Hans` native, `zh-CN` Android) catalogs with English
  fallback; Traditional Chinese is not shipped and falls back to English.
- **Tools.** Native router inspection, address/key/offline-key utilities,
  base32/Base64 helpers, family tool, firewall renderer, verification
  tools and the Perl `i2pdctl` client. See the
  [tool inventory](docs/tools/provenance.md).

## Distribution and installation

Release assets are built by manually dispatched GitHub Actions on the
exact tagged commit and are published on the GitHub Releases page:

- reproducible source archive with `BUILDINFO` and `SHA256SUMS`;
- Linux x86_64 component archive plus Debian/Ubuntu binary packages and a
  fully static musl router build;
- OpenBSD amd64 install tree with rc.d/service examples and the ports
  recipe;
- Windows x86_64 archive with runtime DLLs, runtime licenses, sample
  configuration and the compiled offline manual;
- signed Android arm64-v8a production APK and its provenance data;
- SPDX SBOM and aggregate `SHA256SUMS` when produced by the selected
  release run.

Verify downloaded files in a clean directory:

```sh
sha256sum -c SHA256SUMS
```

Check each bundle's `BUILDINFO` to confirm the version, full commit SHA,
platform and CI run/attempt. Never install an unsigned Android build or
replace the existing production signing certificate. The public signing
certificate fingerprint is documented in
[docs/android-release-signing.md](docs/android-release-signing.md).
Linux packages and archives require the documented system libraries unless
using the static build; Windows packages require the bundled runtime DLLs.
Do not publish or distribute `debug` APKs, build caches or test binaries.

## Requirements

| Target | Requirements |
|---|---|
| Linux | GCC 13+ or Clang 17+, CMake 3.24+, Ninja, Boost program_options 1.74+ (Boost 1.81+ with JSON/URL for torrents), zlib, OpenSSL 3.0.2+ or feature-probed 4.x, optional MiniUPnPc 2.2.6+, ncursesw for TUI |
| OpenBSD | Base Clang/libc++, LibreSSL 4.0+, pledge/unveil, ncursesw for TUI |
| Windows | MSVC 19.35+ with vcpkg or MSYS2/Clang64, CMake 3.24+, Ninja, Windows 10+ |
| Android | Android 10 (API 29)+, build JDK 25, SDK 37, Build Tools 37.0.0, NDK r30 LTS+, Gradle 9.9.4, AGP 9.4.1 |

See [dependencies](docs/dependencies.md), [installation and upgrade](docs/user-guide/install.md),
[configuration](docs/user-guide/configuration.md) and
[platform build guides](docs/devs/building/unix.md).

## Known limitations

- Live multi-day operation, broad Internet NAT traversal, floodfill churn
  and complete Java-to-native transport interoperability are not certified
  by this release. The pinned Java comparison target is I2P Java 2.14.1;
  review [interoperability](docs/INTEROPERABILITY.md) and
  [functional parity](docs/FEATURE-PARITY.md) before relying on optional
  features.
- Linux direct SSU2/NTCP2, signer and reseed-verifier roles are optional
  and narrow; the core still owns other sockets and part of persistence.
  Windows AppContainer/LPAC and OpenBSD on-demand broker/respawn paths
  remain limited, and Android process separation shares one app UID.
- Some Java parity work is intentionally deferred: non-floodfill
  DatabaseLookup/go-away replies, LeaseSet receipt/client-subDB
  separation, reverse blind-data cache/client MetaLeaseSet resolution,
  secret-blinded b33/I2CP support, RSA signing/key generation, Sybil
  analysis, layered torrent bandwidth and advanced uploader ranking,
  creation metadata options and the Android first-run wizard. The native
  router does not claim full Java feature equivalence.
- Linux x86_64, OpenBSD amd64, Windows x86_64 and Android arm64-v8a are
  the maintained release build targets in the current CI matrix; other
  architectures are source-build paths unless a concrete artifact was
  generated and verified from the tagged commit.
- Reproducible source archives and checksums do not by themselves prove
  reproducible native binaries across different toolchains or signers.
  The readiness register records the exact coverage and open evidence
  gaps. Do not treat an unverified platform or feature as supported.

## Maintainer publication checklist

1. Keep `main` clean and update the single product triple in
   `libi2pd/version.h` plus generated package/Android/manual metadata.
   Never create a version branch; never modify the configured Git identity
   or signing settings.
2. Commit and push the reviewed candidate to `main`, then dispatch the
   complete manual matrix from `main` at that exact SHA (including strict
   warning runs, provider lanes, platform tests, Android UI, packaging,
   recovery/source, sanitizers, fuzz smoke, security and agent checks).
   Review failed and successful jobs, skips, warnings and artifacts.
3. Only after the exact candidate passes, create an annotated signed tag
   `v4.0.0` on that commit, push only that tag and run the distribution
   workflows from `main` at the same SHA. Verify every artifact, notice,
   signature certificate and checksum before uploading.
4. Create the GitHub Release as a draft, upload all verified assets and
   aggregate `SHA256SUMS`, check remote digests, then publish as a normal
   latest stable release (not a prerelease). Keep draft/checklist steps and
   publication authority separate; never move or replace a published tag.
5. Record the release URL, exact commit, run links and remaining limits in
   `PROGRESS.md`, `docs/ci/` and the readiness register. Future corrections
   use a new `vX.Y.Z` tag on `main`.

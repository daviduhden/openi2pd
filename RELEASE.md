<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: openi2pd 4.1.0 release notes.
-->

# openi2pd 4.1.0

**Hardening and stability release on the openi2pd 4.0.0 baseline.**

openi2pd 4.1.0 is a native C++23 implementation of the I2P router and
applications. It preserves the I2P wire protocol (0.9.70), network ID 2,
IPC protocol version 6, configuration keys, data paths, service names and
existing persisted and wire formats from 4.0.0. Production builds continue to
ship as `i2pd` and `i2pd-tui`. The [4.1.0 readiness register](docs/release/4.1.0-readiness.md)
tracks the validation matrix, exact tagged commit, manual CI runs, artifacts
and checksums for this release; those entries remain Pending until the tagged
candidate passes validation and publication. The historical
[4.0.0 readiness register](docs/release/4.0.0-readiness.md) remains the record
for the 4.0.0 release.

## Highlights

- Hardening across NTCP2, SSU2, netDb, RouterInfo, LeaseSet, tunnels, I2NP,
  garlic, Streaming, Datagram, SAM, I2CP, BOB, proxies and reseed without a
  wire or persisted-format change.
- Fail-closed crypto and provider handling, including Post-Quantum key
  ownership, Ed25519/RedDSA, ratchet and ML-KEM/X25519 failure paths.
- IPC and privilege-separation corrections across POSIX and Windows channels,
  worker startup, credential checks and platform sandbox plumbing, while the
  existing scoped-role limits remain in place.
- I2PSnark, TUI, Android, localization, tools, build and packaging fixes,
  with the Android application ID and production signing identity unchanged.
- Continued use of the pinned Java 2.14.1 comparison target
  (`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`), with historical 2.13.0 and
  2.14.0 provenance retained and only scoped differential evidence claimed.

## New Features

This is a hardening and stability release. It introduces no new I2P protocol
features, configuration keys, administration surfaces, default services or
persisted formats. The expected release checksum set adds `SHA512SUMS` beside
`SHA256SUMS`; release assembly generates both aggregate manifests from the
exact validated downloaded artifacts, while build workflows emit only
per-bundle `SHA256SUMS` records. That changes release verification metadata
only, not the router.

## Improvements

- **Transport and router protocols.** NTCP2 handshake ownership, option and
  padding snapshots, timeouts, fail-state handling and proxy sequencing were
  tightened. SSU2 session, relay, PeerTest, HolePunch, signature and
  out-of-session handling were hardened within existing message layouts.
- **netDb and publishing.** RouterInfo, LeaseSet and LeaseSet2 parsing,
  expiration, key/option validation, lookup/store correlation, stale-callback
  suppression and artifact persistence were made strictly staged and atomic.
- **Tunnels and client protocols.** Garlic queue wakeups and batch ownership,
  tunnel message and inbound-queue validation, Streaming/Datagram option
  handling, authenticated Datagram3 promotion, SAM/I2CP/BOB session and
  framing ownership, and independent I2CP directional burst limits were
  corrected.
- **Proxies and services.** HTTP/SOCKS header, URL, framing, limit and
  handoff handling, Gzip lifecycle, tunnel filters/targets and reseed
  lifecycle cancellation were hardened while preserving clearnet/private
  target refusal and credential boundaries.
- **I2PSnark and TUI.** Torrent engine, creation, state, comment, DHT/PEX,
  tunnel-timer, storage-worker and RPC handling were hardened. The native TUI
  and daemon TUI IPC now protect recycled command slots and restart sequence
  identity and sanitize terminal controls.
- **Android, tools and build.** Android native bridge, service lifecycle,
  control channel, SAF broker, dialogs, ratings, localization checks and JUnit
  reporting were hardened. Tool CLI validation and private-key writes, CMake
  capability probes, dependency propagation, helper assertions, bundled
  notices and manual workflow parsing were corrected.

## Security and Reliability

- Protocol parsers and state machines reject malformed or stale records before
  mutating live state; RouterInfo, LeaseSet, tunnel, garlic, datagram, SAM,
  I2CP and BOB paths now bound lengths, lifetimes and staged commits more
  consistently.
- X25519, Ed25519/RedDSA, ML-KEM, ratchet tags and AEAD/provider operations
  fail closed. Post-Quantum backends and key material use scoped ownership and
  spans; signature and key-generation failures zero or refuse incomplete
  output instead of publishing partial values.
- IPC endpoints enforce the typed message registry, correlate refusals and
  configuration acknowledgments, retire canceled storage request IDs safely,
  bound stale replies and preserve descriptor/credential ownership checks.
  Worker identity and startup descriptor handling were corrected on Linux,
  OpenBSD and Windows, including OpenBSD imsg ownership. The core still owns
  sockets and part of persistence; these roles are not a declaration of global
  privilege separation.
- Address-book writes stage and replace private artifacts atomically, signed
  updates retain their explicit review path, and reseed keeps signed SU3 and
  trust-anchor checks with bounded lifecycle cancellation.
- Torrent upload reads bind to the current resume claim, stale reads are
  rejected, comment stores bound eviction and retained-text bounds, and
  storage/resume failures cannot authorize serving or promotion.
- Windows COM network state, tray icon and service lifecycle paths, plus
  Debian/static packaging contracts and service definitions, were corrected.

## Protocol Interoperability

- The router still advertises I2P protocol 0.9.70 on network ID 2, and IPC
  remains protocol version 6. No wire or persisted format migration is
  introduced in 4.1.0.
- The pinned Java comparison target remains I2P Java 2.14.1 at peeled commit
  `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`. Historical 2.13.0 and 2.14.0
  audits and fixture provenance remain recorded in
  [docs/INTEROPERABILITY.md](docs/INTEROPERABILITY.md).
- Post-4.0.0 protocol changes are Implemented / static and Pending CI tests.
  Manual differential checks cover scoped cases only; this release does not
  claim full live Java-to-native transport or application interoperability.
  Hybrid handshake differential evidence does not replace live peer sessions
  or application framing tests.
- Retained parity gaps include non-floodfill DatabaseLookup/go-away replies,
  LeaseSet receipt/client-subDB separation, reverse blind-data cache and
  client MetaLeaseSet resolution, secret-blinded b33/I2CP support, RSA
  signing/key generation, Sybil analysis, layered torrent bandwidth and
  uploader ranking, creation metadata options and the Android first-run
  wizard. See [docs/FEATURE-PARITY.md](docs/FEATURE-PARITY.md).

## Performance

No measured throughput, latency or memory benchmark claims are made for
4.1.0. The release is correctness- and bounds-focused. Bounded queues,
batch-scoped wakeups, predicate-based waits, reduced traversal state and
stricter cancellation/ownership may reduce retained memory and unnecessary
work, but those effects are not benchmarked in this release.

## Android

- applicationId remains `dev.uhden.i2pd`; the Java, AIDL and JNI namespace is
  `dev.uhden.i2pd.router`. Existing installation identity, Intent vocabulary
  and app data remain compatible.
- versionName is `4.1.0`. The arm64-v8a production split uses versionCode
  `4010003`, upgrading from `4000003` in 4.0.0, and keeps the existing
  production signing certificate (SHA-256
  `7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`).
  Never install an unsigned APK or replace the production certificate.
- The application retains Java 25 source/class-file targets, Material Design
  3 Views, SDK 37 with minSdk 29, JNI, Binder/AIDL and Storage Access
  Framework support. Native bridge ownership, service lifecycle, control
  channel and SAF broker checks, UI dialog/rating handling, Spanish plural
  forms and JUnit report handling were hardened.
- Android separate processes still share one application UID and are not a
  privilege boundary. Physical-device, TalkBack, tablet, broad API-level
  device, upgrade-with-retained-data and R8-minified release validation remain
  outside the current automated evidence; see the readiness register.

## BitTorrent

- I2PSnark retains I2P-only transport: no clearnet trackers, public UDP DHT
  or peer fallback, and private-swarm restrictions remain enforced.
- Engine, creation, state, comment/rating and moderation handling were
  hardened. Upload reads bind to the current resume claim, stale reads are
  rejected, comment eviction and retained-store bounds are corrected, and
  DHT, PEX, tunnel timer, storage-worker and RPC error paths were tightened.
- Existing persisted torrent state and metainfo layouts are unchanged. Live
  Java/native differential torrent behavior, BEP 12 ordered tracker tiers,
  layered bandwidth/uploader policy and long-running churn remain open or
  pending validation.

## Platform Support

Maintained release artifacts target Linux x86_64 (components, Debian packages
and the static musl package), OpenBSD amd64, Windows x86_64 and the Android
arm64-v8a production APK. macOS, FreeBSD and Solaris are outside the CMake
support matrix and are not supported artifacts. Other architectures remain
source-build paths unless a concrete artifact was generated and verified from
the tagged commit.

| Target | Requirements |
|---|---|
| Linux | GCC 13+ or Clang 17+, CMake 3.24+, Ninja, Boost program_options 1.74+ (Boost 1.81+ with JSON/URL for torrents), zlib, OpenSSL 3.0.2+ or feature-probed 4.x, optional MiniUPnPc 2.2.6+, ncursesw for TUI |
| OpenBSD | Base Clang/libc++, LibreSSL 4.0+, pledge/unveil, ncursesw for TUI |
| Windows | MSVC 19.35+ with vcpkg or MSYS2/Clang64, CMake 3.24+, Ninja, Windows 10+ |
| Android | Android 10 (API 29)+, build JDK 25, SDK 37, Build Tools 37.0.0, NDK r30 LTS+, Gradle 9.9.4, AGP 9.4.1 |

Linux packages and archives require the documented system libraries unless
using the static build. Windows packages require the bundled runtime DLLs and
ship `openi2pd.chm`. OpenBSD service examples and the ports recipe remain
documented under `contrib/openbsd`. See [docs/dependencies.md](docs/dependencies.md),
[installation and upgrade](docs/user-guide/install.md), [configuration](docs/user-guide/configuration.md)
and [platform build guides](docs/devs/building/unix.md).

## Bug Fixes

- Corrected HTTP URL decoding, header and status parsing, Gzip reset/error
  handling, Windows IPv6 MTU and descriptor-zero handling, and null/empty
  input guards in mapping, URL, API and X.509 helpers.
- Fixed RedDSA zero-scalar rejection, KadDHT constrained traversal and
  temporal conversion fallback; mixed test-fixture compile failures under
  GCC, Clang, MSVC/MinGW and sanitizer builds.
- Fixed SAM connect-completion owner `io_context` lifetime, I2CP mutable
  destination pinning, proxy handoff teardown, independent I2CP burst-limit
  accounting and BOB/client command parsing.
- Fixed LeaseSet/NetDb compile and regression fixtures, Reseed MSVC socket
  reads, RouterInfo const identity length handling and local RouterInfo
  address-helper access.
- Fixed TUI recycled command slots across restart, terminal control
  rendering and layout parity, and TUI protocol shadowing diagnostics.
- Fixed Android foreground-service type lookup, dialog/rating control
  ordering, JUnit per-class report checks, locale fixture checks and Spanish
  plural resources.
- Fixed native catalog trailing-space/plural handling, trusted-label
  harvesting, tool fixture paths and CLI validation/key-write ordering, and
  Windows COM/tray/service lifecycle edges.
- Fixed CMake OpenSSL link probes, `Boost::Container` package propagation,
  helper assertion preservation, static RPM bundled notices and Debian static
  `Pre-Depends`; hardened workflow parsing and CTest evidence checks.

## Breaking Changes

- No intentional wire, persisted, configuration-key, data-path or service
  identity changes are introduced. Upgrading from 4.0.0 requires no data
  migration.
- Stricter validation may reject malformed, stale or ambiguous protocol and
  state inputs that older builds tolerated. Check custom tooling or peers
  that relied on the former permissive behavior.
- On Android the Java/AIDL/JNI namespace moved from `org.openi2pd.router` to
  `dev.uhden.i2pd.router`. applicationId `dev.uhden.i2pd`, Intent vocabulary,
  app data and the production signing certificate are unchanged, so an
  upgrade with the same certificate and a higher version code is the
  supported path.
- Internal C++ library headers and ABI are not promised stable between
  releases; consumers linking the shipped libraries must rebuild against
  4.1.0.
- Release tags remain immutable `vX.Y.Z` tags on validated `main` commits; no
  version branches or older maintenance lines exist.

## Upgrade Instructions

1. Review the [4.1.0 readiness register](docs/release/4.1.0-readiness.md) and
   its listed limitations before deploying. Back up the
   configuration, data directory and payloads privately, preserving ownership
   and permissions. Include router and destination keys, netDb data, tunnel
   definitions, I2PSnark metadata/settings/resume data and address-book files.
2. Stop transfers and stop the service cleanly so workers finish. Keep only
   one writer per data directory and keep the zero-length `i2pd.lock` file;
   never delete or replace it while a process may be active.
3. Upgrade the daemon, libraries, tools and TUI together from matching 4.1.0
   packages or archives. On Debian preserve local conffiles and install the
   matching `i2pd-tui` package. On Windows verify bundled runtime DLLs and the
   offline manual. On OpenBSD retain service-owned data paths and permissions.
4. Android upgrades require the same applicationId `dev.uhden.i2pd` and the
   existing production signing certificate, with versionName `4.1.0` and
   arm64 versionCode `4010003` greater than 4.0.0's `4000003`. Do not install
   an unsigned or debug APK and do not replace the production certificate.
5. Verify `i2pd --version` reports 4.1.0, service startup succeeds, the
   existing router identity and configured clients remain intact, tunnel and
   storage health are normal, and incomplete torrent payloads are rechecked
   before resuming uploads. On failure stop the new service before restoring
   the complete private snapshot and matching previous binaries.

Configuration, router/destination keys, netDb data, tunnel definitions and
I2PSnark state/settings from 4.0.0 are preserved across the upgrade. Never
disclose key material in reports. See [installation and upgrade](docs/user-guide/install.md)
and [configuration](docs/user-guide/configuration.md).

## Known Issues

- Validation scope, exact manual run evidence and retained coverage limits are
  recorded in the [4.1.0 readiness register](docs/release/4.1.0-readiness.md);
  historical 4.0.0 results do not validate 4.1.0.
- Linux direct SSU2/NTCP2, signer and reseed-verifier workers remain optional
  and narrow; the core still owns transport sockets and part of persistence.
  OpenBSD on-demand broker/respawn paths remain limited. Windows
  AppContainer/LPAC and daemon role wiring remain limited. Android process
  separation shares one application UID. No claim of global privilege
  separation is made.
- Live multi-day operation, broad Internet NAT traversal, floodfill churn and
  full live Java-to-native interoperability are not certified. The pinned
  Java target is 2.14.1 with scoped differential cases only; review
  [interoperability](docs/INTEROPERABILITY.md) and
  [functional parity](docs/FEATURE-PARITY.md) before relying on optional
  features.
- Deferred Java parity work remains as listed under Protocol Interoperability.
  The native router does not claim full Java feature equivalence.
- macOS, FreeBSD, Solaris and non-release architectures are not supported
  binary release targets. Reproducible source archives and checksums do not by
  themselves prove reproducible native binaries across toolchains or signers.

## Downloads

At publication, release assets are attached to the GitHub Releases page and
listed with their verified digests and provenance in the
[4.1.0 readiness register](docs/release/4.1.0-readiness.md). The planned
release includes:

- `openi2pd-4.1.0-source.tar.gz`, `openi2pd-4.1.0-source.BUILDINFO`
- `openi2pd-4.1.0-linux-x86_64-components.tar.gz`,
  `openi2pd-4.1.0-linux-x86_64-components.BUILDINFO`
- `i2pd_4.1.0-1_amd64.deb`, `i2pd-tui_4.1.0-1_amd64.deb`,
  `openi2pd-4.1.0-linux-amd64-deb.BUILDINFO`
- `i2pd_4.1.0_linux-all_amd64.deb`,
  `openi2pd-4.1.0-linux-amd64-musl-deb.BUILDINFO`,
  `openi2pd-4.1.0-linux-amd64-musl-deb.build-provenance.txt`
- `openi2pd-4.1.0-openbsd-amd64.tar.gz`,
  `openi2pd-4.1.0-openbsd-amd64.BUILDINFO`
- `openi2pd-4.1.0-windows-x86_64.zip`,
  `openi2pd-4.1.0-windows-x86_64.BUILDINFO`
- `openi2pd-4.1.0-android-arm64-v8a.apk`,
  `openi2pd-4.1.0-android-arm64-v8a.build-provenance.json`,
  `openi2pd-4.1.0-android-arm64-v8a.certificate.txt`,
  `openi2pd-4.1.0-android-arm64-v8a.BUILDINFO`
- `openi2pd-4.1.0.spdx.json`
- `LICENSE`, `NOTICE`, `LICENSE.i2pd-tools`
- `SHA256SUMS`, `SHA512SUMS`

## Checksums

No individual checksums are embedded in these release notes. At publication,
release assembly generates the aggregate `SHA256SUMS` and `SHA512SUMS`
manifests from the exact validated downloaded artifacts; build workflows
emit per-bundle `SHA256SUMS` records only. Download the published release
files into a clean directory and verify both manifests from there:

```sh
sha256sum -c SHA256SUMS
sha512sum -c SHA512SUMS
```

Check each bundle's `BUILDINFO` to confirm `version=4.1.0`, the exact
validated commit SHA, platform and CI run/attempt. For Android also verify
`apksigner verify --verbose --print-certs` against the production certificate
fingerprint in [docs/android-release-signing.md](docs/android-release-signing.md).
Do not trust checksums copied from an unverified source, and never install an
unsigned Android build or replace the production signing certificate.

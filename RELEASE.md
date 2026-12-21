<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: openi2pd 4.0.0 release notes.
-->

# openi2pd 4.0.0 release notes

**Unreleased.** Publication is blocked. The candidate commit has yet to
be selected. See the [readiness report](docs/release/4.0.0-readiness.md)
for the current blockers, coverage and precise baseline.

## What ships in the source tree

openi2pd is a native C++23 fork of i2pd. The daemon can operate headless.
It implements NTCP2 and SSU2, IPv4 and IPv6, peer discovery, netDb,
RouterInfo and LeaseSets, encrypted message routing, tunnels, reseeding,
SAM, I2CP, streaming, datagrams and local HTTP and SOCKS proxies.
Provider support gates hybrid post-quantum modes. The router advertises
I2P 0.9.70 on network 2. The product reports 4.0.0.

- Desktop administration uses a local typed interface and a separate
  terminal application. POSIX uses ncursesw and Windows uses the native
  console and named pipes. There is no browser administration service.
- Native I2PSnark supports torrent creation, magnets, file selection,
  verification, resume, trackers, DHT, PEX and seeding over I2P.
  Comment exchange is optional. Treat author labels as unverified.
- Android uses Material 3 Views, Java 25 source, JNI, Binder and the
  Storage Access Framework. UI languages are English, Spanish, Russian
  and Simplified Chinese.
- Auxiliary tools cover router inspection, address conversion, key files
  and local control. The Perl client uses system Perl. Desktop operation
  requires no JVM. See the [tool inventory](docs/tools/provenance.md).
- Process separation depends on the platform and selected mode. Linux
  has narrowly scoped logging, storage, direct SSU2 and RouterInfo
  signing paths. The optional signer requires SSU2 disabled, so the two
  optional roles cannot be deployed together. NTCP2 and other sockets
  remain in the core. Android processes share an app UID.

## Targets and requirements

| Target | Build and deployment considerations |
|---|---|
| Linux | GCC 13+ or Clang 17+, OpenSSL 3.0.2+ or feature-probed 4.x. Inspect the selected kernel's sandbox capabilities. |
| OpenBSD | Base Clang, libc++, LibreSSL 4.0+, pledge and unveil. The port template needs external ports validation. |
| Windows | MSVC 19.35+ with vcpkg or MSYS2. Verify the complete DLL set and compiled help on a clean host. |
| Android | API 29+, build JDK 25 and NDK. Production signing is limited to the authorized arm64 split and existing identity. |

CMake 3.24+, Ninja, Boost program_options 1.74+ and zlib are required
for the standard build. Use Boost 1.81+ with JSON and URL for torrents,
ncursesw for the POSIX TUI and MiniUPnPc for optional UPnP. See the
[dependency inventory](docs/dependencies.md) and [upgrade procedure](docs/user-guide/install.md).
Rebuild native consumers after the internal torrent API changes.

## Known limitations

Native functionality and isolation vary by platform. An isolated mode
must refuse startup if its required capabilities are unavailable.
A canceled storage operation can have partial effects. Check the target
and reverify pieces after an interrupted transfer. Live Java transport,
provider and device coverage is incomplete. See the
[compatibility matrix](docs/FEATURE-PARITY.md) before relying on an
optional feature. This release has no stability certification yet.

## Maintainer checklist

1. Develop exclusively on `main`. Keep the product triple in
   `libi2pd/version.h`. Update package mirrors, APK codes, help and release
   records before validating. Finalize Debian distribution metadata before
   a production package build. Keep the Git identity and signing settings.
2. With publication of source changes separately authorized, freeze the
   full candidate SHA on main. Dispatch the [manual matrix](docs/ci.md)
   against that revision. Include strict warnings, the long recovery run,
   both providers, platform tests, Android UI and package checks. Compare
   every run's head SHA, test inventory, omissions and complete job logs.
   Require zero open P0 or P1 findings. Repeat after any candidate edit.
3. Download each candidate into a separate directory. Match BUILDINFO to
   the trusted CI run, run `sha256sum -c SHA256SUMS` inside that directory
   and check all legal notices. Compare an independent rebuild before
   claiming reproducible binaries. Checksums alone cannot identify a signer.
4. Only with separate signing approval, use the protected Android signer
   and existing Windows identity. Verify the expected certificate fingerprint
   and recompute checksums over the signed deliverables. With an authorized
   configured GPG key, use `gpg --armor --detach-sign SHA256SUMS` and
   `gpg --verify SHA256SUMS.asc SHA256SUMS`. Never provision a replacement
   key as part of this procedure.
5. Publication requires independent authorization. Verify main ancestry
   and the absence of the intended tag. Create an annotated `v4.0.0`
   on the exact validated commit, signed whenever configured. Verify the
   peeled SHA and signature before distribution. Keep publication separate
   from build and test jobs. Never replace published tags. Future releases
   follow the same immutable `vX.Y.Z` scheme on main without version branches.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: README.

Documents project documentation.

-->

# openi2pd

![openi2pd logo](assets/branding/logo-horizontal.svg)

**openi2pd 4.1.0 is the current stable release**, a hardening and stability
release on the 4.0.0 baseline; openi2pd 4.0.0 was the first stable release
under this name. Read the [release notes](RELEASE.md), [change
summary](CHANGELOG.md), [4.1.0 readiness
register](docs/release/4.1.0-readiness.md) and historical [4.0.0 readiness
record](docs/release/4.0.0-readiness.md) before deploying a build.
Development stays on `main`; stable versions use immutable `vX.Y.Z` tags on
validated main commits, with no version branches.

The [4.2.0 changes](docs/releases/4.2.0.md) are awaiting validation.
See the [release checklist](docs/releases/RELEASE-CHECKLIST.md).

openi2pd is an independent fork of [i2pd](https://github.com/PurpleI2P/i2pd),
a C++ implementation of the I2P router. I2P provides encrypted, anonymous
communication for applications and services.

`openi2pd` is the product and visual identity. The logo, color tokens and usage
rules are documented in [docs/branding](docs/branding/README.md), with the
canonical palette in [assets/branding/colors.md](assets/branding/colors.md).

The supported platforms are **Windows, Linux, OpenBSD and Android**. macOS,
FreeBSD and Solaris are outside the CMake support matrix; use upstream i2pd
there. Linux packaging documentation covers Debian/Devuan/Ubuntu, AppArmor
profiles, Arch/Artix (OpenRC/runit/s6/dinit), Fedora 44/45/Rawhide RPMs,
Fedora Atomic/bootc, the SELinux policy, the Linux-only Homebrew/Linuxbrew
tap, local Gentoo/Nix/NixOS/GNU Guix templates, the Windows packaging
contract, blocked FreeBSD/macOS portability records, reproducibility and a
compatibility matrix in [docs/packaging](docs/packaging/README.md). The
default manual packaging matrix on `79cf34a95` passed historically (including
the recorded Debian derivative, Fedora, Arch/Artix, Homebrew and
reproducibility runs); current
follow-up corrections in this tree remain **Implemented / static**,
**Pending CI compilation** and **Pending CI tests** until a fresh manual
dispatch passes. No Debian/Devuan/Ubuntu/Arch/Artix/Fedora/COPR repository,
PPA, AUR package, published RPM/DEB/Pacman assets or Homebrew bottles is
available yet. The product version under review is 4.2.0, and the published 4.1.0
artifacts remain the historical validated release set. The Android UI ships
complete English, Spanish, Russian and Simplified Chinese (`zh-CN`) catalogs; the
native TUI, proxy messages and daemon UI use `en`/`es`/`ru`/`zh-Hans` catalogs
with English fallback, and `zh-TW`/`zh-Hant` fall back to English. See the
[language policy](docs/i18n.md). Documentation remains in English. OpenSSL and
LibreSSL are supported. The HTTP administrative console has been removed.

The executable remains `i2pd`, and existing native configuration files,
service names and data directories remain compatible. OpenBSD services store
data in `/var/i2pd`; Linux services use `/var/lib/i2pd`. The Android
application ID is `dev.uhden.i2pd` with Java namespace
`dev.uhden.i2pd.router`; earlier package IDs have separate app data.

## Build

Install a C++23 compiler (GCC 13+, Clang 17+ or MSVC 19.35+), CMake 3.24+,
Ninja, Boost 1.74+ with program_options (Boost 1.81+ with JSON/URL for the
torrent client), OpenSSL 3.0.2+ or LibreSSL 4.0+, and zlib. UPnP support is
compiled in by default and requires MiniUPnPc 2.2.6+ (API 17). From the
repository root:

```sh
cmake -S build -B build-output -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-output --parallel
```

To omit UPnP support, use `-DWITH_UPNP=OFF`. To build and run the unit tests,
add `-DBUILD_TESTING=ON` and run
`ctest --test-dir build-output --output-on-failure`.

The root `Makefile` is a POSIX make front-end for the same CMake build and
works with BSD make on OpenBSD. It uses the Ninja generator because CMake's
"Unix Makefiles" generator emits GNU make syntax. GNU make is not required by
the CMake build or the POSIX front-end. Targets include
`configure`, `build`, `router`, `tui`, `tools`, `test`, `check` and `install`;
`tests/Makefile` forwards to the root front-end and keeps no second build
configuration. Windows build
instructions are in [build_mingw.cmd](build/build_mingw.cmd).
Windows distribution packages include `openi2pd.chm`. Open it from the
extracted package or the installer's Start menu to browse and search the
manuals offline. See the [Windows manual build guide](docs/build-system.md).

Android app sources are integrated under [android](android/). The app builds
the in-tree router through CMake/JNI; it no longer depends on a Git submodule or
an external i2pd checkout. Development requires OpenJDK 25+, Java 25
source/target, Gradle 9.9.4, AGP 9.4.1, SDK 37 and NDK r30 LTS+. See
[android/README.md](android/README.md)
and [docs/android-java25.md](docs/android-java25.md).

## Packaging

Linux packaging guides live under
[docs/packaging](docs/packaging/README.md), indexed by the
[packaging overview](docs/packaging/README.md), with preserved technical
identifiers `i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd.service`, `/etc/i2pd`,
`/var/lib/i2pd`, `/run/i2pd`, `/var/log/i2pd` and `/usr/share/i2pd` (the
alternative `/etc/openi2pd` path is not introduced). The recipes are
maintained statically; the default `79cf34a95` runs are historical evidence
and current corrections await fresh manual CI compilation and tests:

- [Debian packages](docs/packaging/DEBIAN.md),
  [Devuan packages](docs/packaging/DEVUAN.md) and
  [Ubuntu packages](docs/packaging/UBUNTU.md) share `debian/`
  (`i2pd` plus separate `i2pd-tui`; no hosted repository or PPA).
- [AppArmor profiles](docs/packaging/APPARMOR.md) for the router, TUI and
  container sample.
- [Arch Linux packages](docs/packaging/ARCH.md),
  [Artix Linux packages](docs/packaging/ARTIX.md) and the
  [Pacman package contract](docs/packaging/PACMAN.md) for OpenRC/runit/s6/
  dinit; no AUR or official repository publication.
- [Fedora RPM packages](docs/packaging/FEDORA.md) for Fedora 44/45/Rawhide,
  including the split `i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd-selinux` and
  `i2pd-doc` subpackages, and
  [Fedora Atomic and bootc](docs/packaging/FEDORA-ATOMIC.md) for
  Silverblue/Kinoite/Sway/Budgie Atomic/CoreOS/Universal Blue/Secureblue
  deployments.
- [SELinux policy](docs/packaging/SELINUX.md) for the `openi2pd` policy
  domains, paths, ports and booleans.
- [Homebrew on Linux](docs/packaging/HOMEBREW.md) for the Linux-only
  `daviduhden/homebrew-openi2pd` tap and `brew services` usage; macOS Apple
  Silicon/Intel remains unsupported by openi2pd.
- Static local templates for [Gentoo Linux](docs/packaging/GENTOO.md)
  (`contrib/gentoo/`), [Nix and NixOS](docs/packaging/NIX.md)
  (`contrib/nix/`) and [GNU Guix](docs/packaging/GUIX.md) (`contrib/guix/`);
  none is published to a distribution repository or dynamically validated.
- The [Windows packaging contract](docs/packaging/WINDOWS.md) covering the
  ZIP release helper, Inno Setup installer, compiled `openi2pd.chm` manual
  and `%APPDATA%` preservation, and the blocked portability records for
  [FreeBSD](docs/packaging/FREEBSD.md) and [macOS](docs/packaging/MACOS.md).
- [Reproducibility notes](docs/packaging/REPRODUCIBILITY.md),
  [compatibility matrix](docs/packaging/COMPATIBILITY.md) and
  [init systems](docs/packaging/INIT-SYSTEMS.md).

These packaging additions are maintained statically. Manual runs on
`79cf34a95` passed the default packaging matrix, but follow-up corrections
(strict Arch/Artix namcap/package-set/prefix-map/!debug changes, Debian
metadata/fixture fixes, docs TSV install filter and Homebrew current-tree
source coverage) and the new Gentoo/Nix/NixOS/GNU Guix, Windows, FreeBSD
and macOS templates/design records have not yet been revalidated and remain
**Implemented / static**, **Pending CI compilation** and **Pending CI tests**.
Local VM service starts,
AppArmor/SELinux enforcing, clean-chroot, Fedora Atomic/bootc VM and opted-in
lanes, and Homebrew bottles remain pending or blocked as detailed in the
packaging pages. The published 4.1.0 artifacts, not the current tree,
remain the historical validated release evidence; see the
[4.1.0 readiness register](docs/release/4.1.0-readiness.md).

## Run

Start `build-output/i2pd` for a headless router. If built with `I2PD_BUILD_TUI`
(the default), `i2pd-tui` connects to the local bounded administrative
endpoint (an `AF_UNIX` socket on Unix, `<datadir>/i2pd-tui.sock` by default, or
a local named pipe on Windows); router status is read-only and torrent actions
require explicit confirmation. The router runs without a terminal, stdin or the
TUI. See the [configuration example](contrib/i2pd.conf),
[documentation](docs/index.md), the [fork guide index](docs/index.md) and the
[Windows TUI guide](docs/TUI-WINDOWS.md). OpenBSD configuration is in
[contrib/openbsd](contrib/openbsd). Upstream documentation provenance and the
manual synchronization procedure are recorded in
[docs/upstream-sync.md](docs/upstream-sync.md); MkDocs remains an optional
publication tool and is not a daemon or build dependency.

The former HTTP administrative console has been removed. The I2P HTTP proxy,
HTTP tunnels, reseeding and I2PControl remain available.

Report ordinary issues at <https://github.com/daviduhden/openi2pd/issues>.
Report security vulnerabilities privately through
[GitHub Private Vulnerability Reporting](https://github.com/daviduhden/openi2pd/security/advisories/new);
do not open a public issue for a vulnerability. See
[the security policy](.github/SECURITY.md), [SECURITY.md](SECURITY.md) and
[docs/security/vulnerability-management.md](docs/security/vulnerability-management.md)
for the coordinated disclosure process.

## License

openi2pd source is distributed under the [BSD 3-Clause license](LICENSE)
(`SPDX-License-Identifier: BSD-3-Clause`). Documentation and imported
third-party components retain their respective licenses.
Copyright and attribution for the original i2pd contributors are preserved.

## Continuous integration

CI is manual-only. The workflows cover Linux (GCC and Clang), Windows
(MSYS2/Clang64 and native MSVC plus the compiled manual), OpenBSD (Clang and
LibreSSL), Android, packaging/distribution, release preparation, security and
optional sanitizer/fuzz jobs. The Android job runs Java 25 unit tests, Lint,
the native arm64/x86_64 JNI links and an APK build; API 29 emulator UI and
signing jobs are explicit manual options. The published 4.1.0 validation
matrix is recorded in the [4.1.0 readiness register](docs/release/4.1.0-readiness.md),
alongside the historical [4.0.0 readiness register](docs/release/4.0.0-readiness.md),
the [December CI ledger](docs/ci/parity-december.md) and the GitHub Actions
run history. New changes require fresh manual validation; start a run through
**Actions > Run workflow** (`workflow_dispatch`).

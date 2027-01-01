<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: unix.

Documents project documentation.

-->

# Building on Unix-like systems

This fork supports Linux and OpenBSD as release targets. Windows and Android
have their own instructions. FreeBSD, NetBSD and macOS have an opt-in
development build with `-DI2PD_EXPERIMENTAL_UNIX=ON` and
`-DI2PD_SERVICE_MANAGER=none`; they have no release package and are not
validated release platforms. Solaris and other unlisted systems are rejected
by CMake. See the [platform summary](../../compatibility/supported-platforms.md).

Make sure the dependencies from [requirements](requirements.md) are installed.
The language and ownership work is described in
[C++23 migration](../../cpp23-migration.md); the CMake target/install/test
layout is in [CMake and POSIX Make](../../build-system.md).

## Clone and build

```sh
git clone https://github.com/daviduhden/openi2pd.git
cd openi2pd
cmake -S build -B build-output -G Ninja \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-output --parallel
```

The resulting binaries are `build-output/i2pd` and, when `I2PD_BUILD_TUI` is
enabled, `build-output/i2pd-tui`. Auxiliary tools are in `build-output/tools/`.

The POSIX make front-end performs the same steps:

```sh
CMAKE_BUILD_PARALLEL_LEVEL=8 make
```

Available front-end targets are `configure`, `build`, `all`, `router`, `tui`,
`tools`, `test`, `check`, `install`, `clean` and `dist`. `router`, `tools` and
`test` configure with the TUI disabled, so they do not require ncursesw; use
`make tui` or plain `make` when the TUI is wanted. `tests/Makefile` forwards to
the root front-end instead of keeping a second configuration. Do not pass `-j`
to the front-end; parallelism is controlled by CMake.

## Tests

```sh
cmake -S build -B build-output -G Ninja -DBUILD_TESTING=ON
cmake --build build-output --parallel
ctest --test-dir build-output --output-on-failure
```

Fuzz targets are enabled separately with `-DWITH_FUZZERS=ON` and require
Clang.

## Install

```sh
sudo cmake --install build-output --prefix /usr
```

With `I2PD_BUILD_TOOLS=ON` the install includes all native tools and
`i2pdctl`. The maintained RPM recipes install the router, TUI and tools; the
Debian package set splits the interactive client into `i2pd-tui`. Set
`I2PD_INSTALL_DOCS=OFF` to omit the shared documentation component.

The POSIX front-end can also stage an install; `DESTDIR` is honoured without
changing the configured prefix:

```sh
make PREFIX=/usr DESTDIR=/tmp/stage install
```

### Service installation

Linux service definitions are installed by the `Service` component, separately
from the binaries. Select one manager at configure time:

```sh
cmake -S build -B build-output -G Ninja \
  -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_INSTALL_SYSCONFDIR=/etc \
  -DI2PD_SERVICE_MANAGER=systemd \
  -DI2PD_SERVICE_DIR=/usr/lib/systemd/system
cmake --build build-output --parallel
sudo cmake --install build-output --component Service
sudo cmake --install build-output
```

The supported values are `none`, `systemd`, `openrc`, `runit`, `s6`, `s6-rc`,
`shepherd`, `dinit` and `sysvinit`. Install the router and the component in
the same prefix; custom prefixes and service directories must match the unit
or script's absolute configuration, data, runtime and pidfile paths. The supervised native
definitions keep the daemon in the foreground and must not pass `--daemon`; the
SysV compatibility script backgrounds it through its helper, and the OpenBSD
legacy path is separate. The TUI is an interactive client and has no service.
See [Service management](../../service-management.md) for commands, hardening
and the backgrounding exceptions.

Runtime service-manager start/stop and `systemd-analyze` checks remain pending
manual CI. The published 4.0.0 final-candidate packaging lane recorded Debian
`lintian`/`autopkgtest` and package lifecycle results in the
[4.0.0 readiness register](../../release/4.0.0-readiness.md); later local
changes require a fresh manual dispatch. Nothing here is performed locally.

## CMake options

Pass options as `-D<key>=<value>`:

| Option | Default | Meaning |
|---|---|---|
| `CMAKE_BUILD_TYPE` | none | `Debug`, `Release`, `RelWithDebInfo` |
| `I2PD_BUILD_TOOLS` | ON | Build the auxiliary tools |
| `I2PD_BUILD_TUI` | ON | Build `i2pd-tui` |
| `I2PD_TUI_REQUIRED` | ON | Fail configuration if ncursesw is missing; set OFF for an explicitly TUI-less Unix build |
| `I2PD_BUILD_MAIL` | OFF | Build `i2pd-mail` with ncursesw. Install it with component `Mail`. |
| `I2PD_WITH_OPENPGP` | OFF | Enable GPGME for dynamic Unix mail builds on supported Linux and OpenBSD targets. Runtime opt-in requires `--openpgp DIR`. |
| `I2PD_GPGME_BACKPORT` | OFF | Accept a vendor-maintained 1.x build from 1.18 after verifying its security patches. Do not select by version alone. |
| `I2PD_BUILD_IRC` | OFF | Build the IRC core and, on Unix with ncursesw, the `i2pd-irc` program in component `Irc`. |
| `I2PD_WITH_OTR` | OFF | Request the system libotr provider for private IRC on dynamic Unix builds. |
| `I2PD_APPLICATIONS_REQUIRED` | OFF | Fail configuration if a requested desktop client or provider is unavailable. |
| `I2PD_WARNINGS_AS_ERRORS` | OFF | Treat project-target compiler warnings as errors |
| `I2PD_INSTALL_DOCS` | ON | Install documentation and branding assets; binary manual pages follow their enabled targets independently |
| `I2PD_INSTALL_CONFIG` | ON | Install the sample router configuration, subscriptions and tunnel examples |
| `I2PD_SERVICE_MANAGER` | `none` | Install a service definition for `systemd`, `openrc`, `runit`, `s6`, `s6-rc`, `shepherd`, `dinit` or `sysvinit` |
| `I2PD_SERVICE_DIR` | manager default | Destination for the service unit, script or directory |
| `I2PD_SERVICE_CONFDIR` | `${CMAKE_INSTALL_SYSCONFDIR}/conf.d` | OpenRC `conf.d` installation directory; not the router configuration directory |
| `I2PD_PERL_CRITIC` | OFF | Require `perlcritic` and register the Perl::Critic CTest check; fail configure when unavailable |
| `I2PD_REQUIRE_PERL` | OFF | Fail configuration instead of skipping the Perl-based static checks |
| `I2PD_EXPERIMENTAL_UNIX` | OFF | Allow a development-only FreeBSD, NetBSD or macOS source build; requires `I2PD_SERVICE_MANAGER=none` |
| `I2PD_OPENSSL_EXPECT` | empty | Fail configuration unless the selected provider is `OpenSSL` or `LibreSSL`; `I2PD_OPENSSL_EXPECT_VERSION`/`_MAJOR` check the version |
| `BUILD_TESTING` | OFF | Build unit and protocol tests |
| `WITH_FUZZERS` | OFF | Build libFuzzer targets; requires Clang, `BUILD_TESTING=ON`, ASan+UBSan and `WITH_TORRENTS=ON` |
| `WITH_BINARY` | ON | Build the router |
| `WITH_LIBRARY` | ON | Install libraries and headers |
| `WITH_STATIC` | OFF | Static-link the router where supported |
| `WITH_UPNP` | ON | Require MiniUPnPc 2.2.6/API 17; use `-DWITH_UPNP=OFF` to omit UPnP |
| `WITH_TORRENTS` | ON | Include the BitTorrent client; pass `-DWITH_TORRENTS=OFF` to disable it on Linux or OpenBSD (also supported on Windows) |
| `WITH_HARDENING` | OFF | [Target-specific compiler and linker protections](../../build-system.md#executable-hardening) |
| `WITH_ADDRSANITIZER` | OFF | AddressSanitizer |
| `WITH_THREADSANITIZER` | OFF | ThreadSanitizer |
| `WITH_UNDEFSANITIZER` | OFF | UndefinedBehaviorSanitizer |
| `WITH_LEAKSANITIZER` | OFF | Standalone LeakSanitizer in a separate dynamic build |

List cached options with `cmake -L -S build -B build-output`.

## Debian/Ubuntu

```sh
sudo apt install build-essential cmake ninja-build \
  libboost-program-options-dev libboost-json-dev libboost-url-dev \
  libssl-dev zlib1g-dev libminiupnpc-dev libncurses-dev
sudo apt install perl  # optional: i2pdctl, Perl test helpers
```

MiniUPnPc is required by the default `WITH_UPNP=ON`; pass `-DWITH_UPNP=OFF`
when it is unavailable. Build a package with the maintained `debian/rules`
(CMake + Ninja) or use the manual build above. The old Makefile patches and
EOL Ubuntu packaging were removed.

## Arch/Manjaro

```sh
sudo pacman -S --needed base-devel cmake ninja boost openssl zlib miniupnpc ncurses
```

## Fedora/RHEL/CentOS Stream

```sh
sudo dnf install cmake ninja-build gcc gcc-c++ boost-devel \
  boost-json boost-url openssl-devel zlib-devel miniupnpc-devel ncurses-devel
```

Static Boost is in `boost-static` if needed. RHEL 9 cannot meet the GCC
13/C++23 floor with its default toolchain and does not package Boost.URL for
its Boost 1.75; enable a `gcc-toolset-13` environment and use
`-DWITH_TORRENTS=OFF` before attempting that platform.

## OpenBSD

```sh
doas pkg_add cmake ninja boost miniupnpc ncurses
# Optional desktop clients/providers:
doas pkg_add pkgconf libotr libgcrypt gpgme gnupg
```

OpenSSL is provided as LibreSSL in base; OpenI2Pd requires LibreSSL 4.0 or
newer and Clang 17+ (OpenBSD 7.7+). The default TUI needs wide-character `ncursesw` from
`devel/ncurses`, and C++23 needs base Clang 17+ or `ports-gcc`. Build with
CMake/Ninja or with the POSIX make front-end
(`bmake`):

```sh
cmake -S build -B build-output -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-output --parallel
```

The OpenBSD service layout and `pledge`/`unveil` notes are in
[`contrib/openbsd/README.md`](https://github.com/daviduhden/openi2pd/blob/main/contrib/openbsd/README.md). Do not use
`gmake`: it is not required by this tree. Runtime evidence, including the TUI
socket, pidfile, log worker and SIGHUP/SIGUSR1 checks, is described in
[OpenBSD validation](../../security/openbsd-validation.md). The optional Perl
client is documented in [i2pdctl](../../tools/i2pdctl.md) and
[Perl migration](../../development/perl-migration.md).

## Experimental and unsupported platforms

FreeBSD, NetBSD and macOS use a separate development configuration:

```sh
cmake -S build -B build-port -G Ninja -DI2PD_EXPERIMENTAL_UNIX=ON \
  -DI2PD_SERVICE_MANAGER=none -DCMAKE_BUILD_TYPE=Release
```

These ports have no release package or complete runtime evidence. Kernel
sandbox and service details are in [FreeBSD](../../packaging/FREEBSD.md),
[NetBSD](../../packaging/NETBSD.md) and [macOS](../../packaging/MACOS.md).
Solaris and other unlisted systems are rejected by CMake; upstream i2pd may
support them.

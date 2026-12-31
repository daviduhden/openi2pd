<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Build and test openi2pd

This guide is for building the source tree locally. Run desktop commands from
the repository root. The CMake source directory is `build/`. Use a different
output directory for each toolchain, provider or sanitizer so cached probes and
build files stay separate.

For a first build, follow the quick start below. For supported and
experimental targets, see the [platform summary](../compatibility/supported-platforms.md)
and the detailed [requirements](../devs/building/requirements.md). The
complete option, target and install-component reference is in
[CMake and POSIX Make](../build-system.md).

## Prerequisites

The default desktop configuration needs the following components. Install
development headers as well as the shared libraries.

| Requirement | Minimum and notes |
|---|---|
| CMake | 3.24 or newer. Presets in `build/CMakePresets.json` require CMake 3.25+. |
| Ninja | 1.10 or newer. Required by the POSIX make front-end and maintained manifests; CMake's Unix Makefiles generator may be used elsewhere except OpenBSD. |
| C++23 compiler | GCC 13+, Clang 17+ or MSVC 19.35+ (Visual Studio 2022 17.5). |
| Boost | 1.81+ with `program_options`, `json` and `url` when torrents are enabled (the default). Static torrent builds also link compiled `Boost.Container` when present. With `-DWITH_TORRENTS=OFF`, the floor is 1.74 with `program_options`. |
| OpenSSL or LibreSSL | OpenSSL 3.0.2+ or LibreSSL 4.0+. SSL and Crypto must come from the selected installation; CMake probes individual APIs. |
| zlib | 1.2.11+. |
| MiniUPnPc | 2.2.6 / API 17 when `WITH_UPNP=ON` (the default); API 18 is selected when available. Disable with `-DWITH_UPNP=OFF`; the Android JNI build also enables UPnP by default. |
| ncursesw | Unix terminal interface (`i2pd-tui`, `i2pd-mail`, `i2pd-irc`). Windows uses the native Win32 console/VT backend and needs no curses library. Disable the TUI with `-DI2PD_BUILD_TUI=OFF` or allow degradation with `-DI2PD_TUI_REQUIRED=OFF`. |
| Perl | Test helpers and maintenance tools; generally 5.16+ with core modules. Use `-DI2PD_REQUIRE_PERL=ON` to make missing Perl a configuration error. The router and native binaries run without Perl; `i2pdctl` needs it. |

See the [dependency reference](../dependencies.md) for platform package
lists and provider details.

## Quick start on Linux and OpenBSD

Configure a release build with tests enabled, build it and run CTest:

```sh
cmake -S build -B out/native -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build out/native
ctest --test-dir out/native --output-on-failure
```

Check the configuration summary for the selected compiler, cryptographic
provider and enabled components. On OpenBSD use Ninja and the system Clang
toolchain; the system LibreSSL meets the provider floor. Add
`-DI2PD_OPENSSL_EXPECT=LibreSSL` to reject a different provider, or
`-DI2PD_OPENSSL_EXPECT_VERSION=...` to require an exact version. This option
checks discovery and fails configuration on a mismatch. Use
`-DOPENSSL_ROOT_DIR=/path/to/prefix` (or `CMAKE_PREFIX_PATH`) to guide
discovery when several installations coexist.

Build selected targets when you do not need everything:

```sh
cmake --build out/native --target i2pd
cmake --build out/native --target i2pd-tui
cmake --build out/native --target i2pd-mail i2pd-irc
```

`libi2pd`, `libi2pdclient`, `libi2pdlang` and `i2pd_privsep` are built as
dependencies of these targets. `i2pd-mail` and `i2pd-irc` are optional and
are only created when `I2PD_BUILD_MAIL=ON` / `I2PD_BUILD_IRC=ON` at configure
time. Auxiliary tools are built by default when `I2PD_BUILD_TOOLS=ON` and
installed by the `Tools` component.

### CMake presets

The presets live next to the CMake entry point and require CMake 3.25+:

```sh
cd build
cmake --preset default
cmake --build --preset default
ctest --preset default
cmake --install --preset default
```

`default` selects Ninja, Release and tests; `portable` disables UPnP, the TUI
and tests; `ci-linux` enables the TUI, tools and documentation.

### POSIX make front-end

The root POSIX `Makefile` delegates to CMake and defaults to Ninja. It does
not require GNU make and works with BSD make (`bmake`) as well as POSIX make.

```sh
make BUILD_DIR=out/posix CMAKE_FLAGS="-DCMAKE_BUILD_TYPE=Release"
make BUILD_DIR=out/posix test
```

Available targets are `configure`, `build`, `all`, `router`, `tui`, `tools`,
`test`, `check`, `install`, `clean` and `dist`. `router`, `tools` and `test`
configure with `-DI2PD_BUILD_TUI=OFF` so they do not require ncursesw; plain
`make` or `make tui` enables the TUI. `tests/Makefile` forwards to the root
front-end instead of keeping a second configuration. Use
`CMAKE_BUILD_PARALLEL_LEVEL` for parallelism; do not pass `-j` to the
front-end.

For packaging, set the final prefix at configuration time and stage the
installation separately. For example, after configuring with
`-DCMAKE_INSTALL_PREFIX=/usr`, run
`DESTDIR="$PWD/stage" cmake --install out/native` on Unix. Inspect
`stage/usr` against the [package manifests](../packaging/README.md).

## Windows and other desktop targets

In an MSYS2 CLANG64 shell with matching Clang64 dependencies, use the Ninja
sequence above with `-DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++`.
See the [Windows build guide](../devs/building/windows.md) and
[Windows packaging](../packaging/WINDOWS.md). Visual Studio 2022 x64 is
supported with MSVC 19.35+; for a multi-configuration generator select Release
with `--config Release` on the build and `-C Release` on CTest.

Optional desktop clients are disabled by default. Configure with
`-DI2PD_BUILD_MAIL=ON` and/or `-DI2PD_BUILD_IRC=ON`; enable `I2PD_WITH_OPENPGP`
or `I2PD_WITH_OTR` only with a supported provider installed. Use
`-DI2PD_APPLICATIONS_REQUIRED=ON` when a requested client or provider must not
be silently skipped. See [mail](../user-guide/mail/terminal.md),
[IRC](../user-guide/irc/README.md) and
[platform capabilities](../architecture/platform-capabilities.md).

## Experimental Unix ports

The development tree can target FreeBSD, NetBSD or macOS with an explicit
option. These ports have no release package and are not validated release
platforms. Solaris and other unlisted systems are rejected by CMake. Use a
separate build directory and an unprivileged account. The same C++23, Boost
and OpenSSL or LibreSSL requirements apply; point CMake at the selected prefix
if the libraries live outside the compiler's default search path.

```sh
cmake -S build -B out/port -G Ninja -DI2PD_EXPERIMENTAL_UNIX=ON \
  -DI2PD_SERVICE_MANAGER=none -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build out/port
ctest --test-dir out/port --output-on-failure
```

The checks in [UnixPort.cmake](../../build/cmake/UnixPort.cmake) link against
the selected SDK. Kernel permissions and sandbox enforcement need separate
runtime checks. Expect `test-unix-peer` to use a private pathname and
`test-unix-port-policy` to reject unavailable worker roles.

| Port | Local administration | Worker boundary |
|---|---|---|
| [FreeBSD](../packaging/FREEBSD.md) | `getpeereid` on a connected local stream | Two inherited storage roots in separate Capsicum workers. Check the kernel and credentials on each host. |
| [NetBSD](../packaging/NETBSD.md) | [`LOCAL_PEEREID`](https://man.netbsd.org/unix.4) at `SOL_LOCAL` on the connected stream | No enabled worker profile. Do not rely on pathname identity on an anonymous socket pair. |
| [macOS](../packaging/MACOS.md) | `getpeereid` on a connected local stream | No enabled worker profile or local sequenced packet transport. Use dynamically linked system libraries. |

Target-specific init files and published packages have a separate
[compatibility matrix](../packaging/COMPATIBILITY.md). The development switch
leaves the supported targets unchanged. See the
[platform summary](../compatibility/supported-platforms.md).

## Android

Use OpenJDK 25, Gradle 9.9.4 (wrapper-pinned), Android Gradle Plugin 9.4.1,
Android SDK platform 37, Build Tools 37.0.0, CMake 4.1.2, NDK 30.0.16248370 by
default, and native dependencies built for the target ABI with the `c++_shared`
STL. Set the SDK and NDK paths as described in the
[Android build guide](../devs/building/android.md). Replace the example prefix
with the directory containing the Android headers and libraries.

```sh
cd android
./gradlew :i2pd:assembleDebug :i2pd:testDebugUnitTest :i2pd:lintDebug \
  -Pi2pd.cmakeArgs="-DCMAKE_PREFIX_PATH=/path/to/android/dependencies"
```

Use `:i2pd:connectedDebugAndroidTest` with an emulator or device for
instrumentation. JVM tests alone cannot exercise Android permissions or
document providers. Development builds enable the optional mail and IRC
screens; disable them with `-Pi2pd.mail=false` or `-Pi2pd.irc=false`. Only the
arm64 release split is eligible for production signing. See
[Java 25 on Android](../android-java25.md) and
[APK signing](../android-release-signing.md).

## Select tests for a change

Use `ctest --test-dir out/native -N` to list registered tests and
`ctest --test-dir out/native -L <label> --output-on-failure` to select a
group. Labels include `unit`, `integration`, `platform`, `ipc`, `security`,
`memory`, `tui`, `torrent`, `interop`, `static` and `ci`. Check skips and
prerequisites before drawing conclusions. A test excluded at configure time
cannot appear as a failure, and platform-only fixtures register only when the
host supports them.

- For memory and undefined-behavior checks, configure a separate Unix build
  with `-DBUILD_TESTING=ON -DWITH_ADDRSANITIZER=ON -DWITH_UNDEFSANITIZER=ON`.
  Use a separate build with `-DWITH_THREADSANITIZER=ON` and tests enabled for
  races, or `-DWITH_LEAKSANITIZER=ON` alone for standalone LeakSanitizer.
  Leave `WITH_STATIC` off. Repeat the build and CTest steps for each
  [configuration](../testing.md).
- For differential tests on Linux, install a JDK 17+ and point
  `-DI2PD_INTEROP_REFERENCE=/path/to/i2p.i2p` at the matching read-only Java
  checkout. Enable tests and select `-DI2PD_INTEROP_IDENTITY=ON`,
  `-DI2PD_INTEROP_HYBRID=ON` or `-DI2PD_INTEROP_SU3=ON` as appropriate.
  Build before running `ctest --test-dir out/native -L interop --output-on-failure`
  against that configured tree. Use `-DI2PD_INTEROP_FIXTURE_REFERENCE` for the
  read-only historical fixture corpus.
- For integration work, follow the [interoperability scenarios](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/README.md)
  in an isolated network with synthetic identities. Record each sender and
  receiver separately. Fixture agreement does not establish a successful
  end-to-end transfer.
- For fuzzing, use Clang with `WITH_FUZZERS=ON`, `BUILD_TESTING=ON`,
  `WITH_ADDRSANITIZER=ON`, `WITH_UNDEFSANITIZER=ON` and `WITH_TORRENTS=ON`.
  See the [fuzz target list](../testing.md#fuzz-targets).

Continue with the [developer guide](../developer-guide/README.md) for APIs
and the [architecture overview](../architecture.md) for service ownership.

## Trace a failure

Build a separate `RelWithDebInfo` tree to retain symbols. In the failing
tree, first list tests with `ctest --test-dir out/native -N`. To isolate the
compile-free build contract, for example, run the following command.

```sh
ctest --test-dir out/native -R '^build-system-static$' --output-on-failure --no-tests=error
```

If no test matches, inspect `BUILD_TESTING` and the platform and feature
conditions in `tests/CMakeLists.txt`. For link errors compare the command
from `cmake --build out/native --verbose` with the library versions
selected at configure time. For a runtime failure, keep the exact image,
symbols and input together. Remove credentials and local identifiers from
the reproduction before sharing it.

See the [testing guide](../testing.md), the
[regression guide](../testing.md) and
[Perl tools](perl-migration.md) for specific checks.

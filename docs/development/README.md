<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Build and test openi2pd

Run desktop commands from the repository root. The CMake source directory
is `build/`. Choose a different output directory for each toolchain, provider
or sanitizer so cached paths and probe results stay separate.

## Dependencies

Use CMake 3.24 or newer, Ninja, a C++23 standard library and GCC 13+,
Clang 17+ or MSVC 19.35+. Install development headers as well as libraries.
The default desktop configuration needs the following components.

| Dependency | How the build uses it |
|---|---|
| Boost 1.81+ | Program_options, JSON and URL. Static torrent builds also need compiled Boost.Container. With `-DWITH_TORRENTS=OFF`, the minimum is 1.74 with Program_options. |
| OpenSSL 3.0.2+ or LibreSSL 4.0+ | Both SSL and Crypto must come from the selected installation. CMake probes individual APIs. |
| zlib 1.2.11+ | Compression support |
| MiniUPnPc 2.2.6+ | Required unless configured with `-DWITH_UPNP=OFF` |
| ncursesw | Unix terminal interface. Windows uses a native console backend. Use `-DI2PD_BUILD_TUI=OFF` for a headless build. |
| Perl | Test helpers and maintenance tools. Use `-DI2PD_REQUIRE_PERL=ON` to make missing Perl a configuration error. |

See the [dependency reference](../dependencies.md) for platform details and
[build options](../build-system.md) for component selection.

## Linux and OpenBSD

For a release build with tests enabled, use the following sequence.

```sh
cmake -S build -B out/native -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build out/native
ctest --test-dir out/native --output-on-failure
```

Check the configuration summary for the compiler, cryptographic provider
and enabled components. On OpenBSD use Ninja and the system Clang toolchain.
Add `-DI2PD_OPENSSL_EXPECT=LibreSSL` to reject a different provider. This
option checks discovery. Use `-DOPENSSL_ROOT_DIR=/path/to/prefix` to guide
discovery when several installations coexist.

The root POSIX Makefile provides another route to the same build graph.
It defaults to Ninja and accepts the following targets.

```sh
make BUILD_DIR=out/posix CMAKE_FLAGS="-DCMAKE_BUILD_TYPE=Release"
make BUILD_DIR=out/posix test
```

Use `CMAKE_BUILD_PARALLEL_LEVEL` to control concurrency. For packaging, set
the final prefix at configuration time and stage the installation separately.
For example, after building with `-DCMAKE_INSTALL_PREFIX=/usr`, run
`DESTDIR="$PWD/stage" cmake --install out/native` on Unix. Inspect
`stage/usr` against the [package manifests](../packaging/README.md).

## Windows and other desktop targets

In an MSYS2 CLANG64 shell with matching dependencies, use the Ninja sequence
above with `-DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++`. See
[Windows packaging](../packaging/WINDOWS.md) for distribution details.
The Visual Studio 2022 x64 workflow covers selected targets. For a
multi-configuration generator, select Release with `--config Release` on
the build and `-C Release` on CTest.

## Experimental Unix ports

The development tree can target FreeBSD, NetBSD or Darwin with an
explicit option. These ports have no release package. Use a separate
build directory and an unprivileged account. The same C++23, Boost and
OpenSSL or LibreSSL requirements apply. Point CMake at the selected
prefix if the libraries live outside the compiler's default search path.

```sh
cmake -S build -B out/port -G Ninja -DI2PD_EXPERIMENTAL_UNIX=ON \
  -DI2PD_SERVICE_MANAGER=none -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build out/port
ctest --test-dir out/port --output-on-failure
```

The checks in [UnixPort.cmake](../../build/cmake/UnixPort.cmake) link
against the selected SDK. Kernel permissions and sandbox enforcement
need separate runtime checks. Expect `test-unix-peer` to use a private
pathname and `test-unix-port-policy` to reject unavailable worker roles.

| Port | Local administration | Worker boundary |
|---|---|---|
| [FreeBSD](../packaging/FREEBSD.md) | `getpeereid` on a connected local stream | Two inherited storage roots in separate Capsicum workers. Check the kernel and credentials on each host. |
| [NetBSD](../packaging/NETBSD.md) | [`LOCAL_PEEREID`](https://man.netbsd.org/unix.4) at `SOL_LOCAL` on the connected stream | No enabled worker profile. Do not rely on pathname identity on an anonymous socket pair. |
| [macOS](../packaging/MACOS.md) | `getpeereid` on a connected local stream | No enabled worker profile or local sequenced packet transport. Use dynamically linked system libraries. |

Target-specific init files and published packages have a separate
[compatibility matrix](../packaging/COMPATIBILITY.md). The development
switch leaves the supported targets unchanged.

## Android

Use OpenJDK 25, Android SDK 37, the pinned NDK and CMake versions, and native
dependencies built for the target ABI. Set the SDK and NDK paths as described
in the [Android build guide](https://github.com/daviduhden/openi2pd/blob/main/android/README.md). Replace the example
prefix below with the directory containing the Android headers and libraries.

```sh
cd android
./gradlew :i2pd:assembleDebug :i2pd:testDebugUnitTest :i2pd:lintDebug -Pi2pd.cmakeArgs="-DCMAKE_PREFIX_PATH=/path/to/android/dependencies"
```

Use `:i2pd:connectedDebugAndroidTest` with an emulator or device for
instrumentation. JVM tests alone cannot exercise Android permissions or
document providers. See [APK signing](../android-release-signing.md) for
release builds.

## Select tests for a change

Use `ctest --test-dir out/native -N` to list registered tests. Check skips
and prerequisites before drawing conclusions. A test excluded at configure
time cannot appear as a failure.

- For memory and undefined behavior checks, configure a separate Unix build
  with `-DBUILD_TESTING=ON -DWITH_ADDRSANITIZER=ON -DWITH_UNDEFSANITIZER=ON`.
  Use a separate build with `-DWITH_THREADSANITIZER=ON` and tests enabled for
  races or `-DWITH_LEAKSANITIZER=ON` alone for leaks. Leave `WITH_STATIC` off.
  Repeat the build and CTest steps for each [configuration](../testing.md).
- For differential tests on Linux, install a JDK 17+ and point
  `-DI2PD_INTEROP_REFERENCE=/path/to/i2p.i2p` at the matching read-only Java
  checkout. Enable tests and select `-DI2PD_INTEROP_IDENTITY=ON`,
  `-DI2PD_INTEROP_HYBRID=ON` or `-DI2PD_INTEROP_SU3=ON` as appropriate.
  Build before running `ctest --test-dir out/native -L interop --output-on-failure`
  against that configured tree.
- For integration work, follow the [interoperability scenarios](https://github.com/daviduhden/openi2pd/blob/main/tests/interop/README.md)
  in an isolated network with synthetic identities. Record each sender and
  receiver separately. Fixture agreement does not establish a successful
  end-to-end transfer.

Continue with the [developer guide](../developer-guide/README.md) for APIs
and the [architecture overview](../architecture.md) for service ownership.

## Trace a failure

Build a separate `RelWithDebInfo` tree to retain symbols. In the failing
tree, first list tests with `ctest --test-dir out/native -N`. To isolate
the compile-free build contract, for example, run the following command.

```sh
ctest --test-dir out/native -R '^build-system-static$' --output-on-failure --no-tests=error
```

If no test matches, inspect `BUILD_TESTING` and the platform and feature
conditions in `tests/CMakeLists.txt`. For link errors compare the command
from `cmake --build out/native --verbose` with the library versions
selected at configure time. For a runtime failure, keep the exact image,
symbols and input together. Remove credentials and local identifiers from
the reproduction before sharing it.

See the [regression guide](../BUILD-REGRESSIONS.md) and
[Perl tools](perl-migration.md) for specific checks.

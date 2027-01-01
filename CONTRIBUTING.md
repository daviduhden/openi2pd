<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Contributing to OpenI2Pd

Start with a small, reproducible problem or a focused improvement. Check
[current priorities](ROADMAP.md) and discuss new dependencies, protocol
changes and storage migrations before submitting a patch. Ordinary bugs and
feature proposals belong in the
[issue tracker](https://github.com/daviduhden/openi2pd/issues);
security reports follow [SECURITY.md](SECURITY.md).

## Set up and build

Install the [dependencies](docs/dependencies.md) first. The build uses
CMake 3.24 or newer, Ninja, a C++23 compiler (GCC 13+, Clang 17+ or MSVC
19.35+), Boost 1.81+ (1.74 with `WITH_TORRENTS=OFF`), OpenSSL 3.0.2+ or
LibreSSL 4.0+, zlib 1.2.11+, MiniUPnPc 2.2.6+ unless `WITH_UPNP=OFF`,
ncursesw for the Unix TUI, and Perl 5.16+ for tools and optional checks.
The CMake source directory is `build/`. Use a separate output directory for
each toolchain, provider or sanitizer configuration.

On Linux and OpenBSD, a release build with tests enabled uses:

```sh
git clone https://github.com/daviduhden/openi2pd.git
cd openi2pd
cmake -S build -B out/native -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build out/native
ctest --test-dir out/native --output-on-failure --no-tests=error
```

The root POSIX `make` front-end delegates to the same CMake graph and does
not require GNU make:

```sh
make BUILD_DIR=out/posix CMAKE_FLAGS="-DCMAKE_BUILD_TYPE=Release"
make BUILD_DIR=out/posix test
```

A staged install from a configured tree can be produced with:

```sh
cmake -S build -B out/install -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_INSTALL_SYSCONFDIR=/etc
cmake --build out/install --parallel
DESTDIR="$PWD/stage" cmake --install out/install
```

On Windows in an MSYS2 CLANG64 shell with matching dependencies, use the
same Ninja sequence with the Clang compiler selection documented in the
[Windows build guide](docs/devs/building/windows.md):

```sh
cmake -S build -B out/win -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build out/win --parallel
ctest --test-dir out/win --output-on-failure
```

For Android, use OpenJDK 25, Android SDK platform 37, Build Tools 37.0.0,
the pinned NDK/CMake versions and native dependencies built for the target
ABI. See the [Android build guide](docs/devs/building/android.md) for the
full prerequisites and reproducible CI layout:

```sh
cd android
./gradlew :i2pd:assembleDebug :i2pd:testDebugUnitTest :i2pd:lintDebug \
  -Pi2pd.cmakeArgs="-DCMAKE_PREFIX_PATH=/path/to/android/dependencies"
```

See the [development guide](docs/development/README.md) for OpenBSD,
experimental Unix ports, cross compilation, component options and install
components, and [CMake and POSIX Make](docs/build-system.md) for the full
option table. Optional mail and IRC clients use `I2PD_BUILD_MAIL=ON` and
`I2PD_BUILD_IRC=ON`; providers require `I2PD_WITH_OPENPGP=ON` or
`I2PD_WITH_OTR=ON`. They are separate programs and do not enable any
network service until configured.

## Find the right component

| Change | Where to start | Check alongside it |
|---|---|---|
| Routing, cryptography and message formats | `libi2pd/` | [Protocol contracts](docs/protocols/README.md), [architecture](docs/architecture.md) and fixtures in `tests/interop/` |
| Client services and torrents | `libi2pd_client/` | Callers in `daemon/`, `tui/`, `android/` and the [torrent guides](docs/torrent/architecture.md) |
| Daemon lifecycle and configuration | `daemon/` | [Service management](docs/service-management.md) and [configuration reference](docs/user-guide/configuration.md) |
| Terminal interface | `tui/` | [TUI and IPC](docs/tui-ipc.md), [TUI on Windows](docs/TUI-WINDOWS.md) and the [terminal handbook](docs/user-guide/tui/README.md) |
| Worker operations and isolation | `privsep/` | Both IPC endpoints and the [capability model](docs/security/process-capabilities.md) |
| Android application and JNI | `android/`, `applications/` | [Android build](docs/devs/building/android.md), [Java 25 on Android](docs/android-java25.md) and [JNI status](docs/android-jni-status.md) |
| Optional mail and IRC | `mail/`, `irc/`, `applications/` | [Mail architecture](docs/architecture/mail.md), [IRC architecture](docs/architecture/irc.md) and [compatibility notes](docs/user-guide/irc/README.md) |
| Tools, packaging and documentation | `tools/`, `contrib/`, `debian/`, `man/`, `docs/` | Install components, manual pages and the [distribution matrix](docs/packaging/COMPATIBILITY.md) |

## Code conventions

- Follow the [architecture](docs/architecture.md) and keep dependencies
  pointed toward the core. Keep service and daemon headers out of `libi2pd/`;
  client services in `libi2pd_client/` may use the core, and daemon
  orchestration belongs in `daemon/`.
- Use C++23 with explicit ownership, bounded input, cancellation behavior
  and no C++17/C++20 fallback. Keep the existing `std::expected`
  portability shim for OpenBSD libc++ rather than replacing it with a
  project-specific error type.
- Prefer standard or existing Boost facilities; follow the repository's
  `.clang-format` for C++ and Java. Use `libi2pd/I2PEndian.h` for binary
  byte-order handling instead of compiler-specific fallbacks. Keep generated
  JNI headers intact, and preserve executable bits when changing Perl or
  shell scripts.
- Follow the [coding guidelines](docs/about/contributing.md). Do not add a
  dependency without prior discussion, configure-time downloads, submodules
  or a web console. Source lists are explicit in `build/CMakeLists.txt` and
  `tests/CMakeLists.txt`; use CMake/Ninja or the POSIX make front-end, not
  GNU make rules.
- Android uses Java 25 and Material 3 Expressive Views. Keep phone, tablet,
  resizing, accessible input and all four interface languages in scope.
  Preserve branding, technical names, stored formats and the existing
  `i2pd` service and path names.
- Document public contracts and update the relevant Markdown guide, man
  page, examples, install manifests and translations in the same change.
  Follow [source documentation rules](docs/source-documentation.md) and the
  [language policy](docs/i18n.md). Do not overwrite fork-specific C++23,
  IPC, TUI, BitTorrent, Android, CMake, Perl or OpenBSD pages with a bulk
  upstream copy; record upstream synchronization in
  [docs/upstream-sync.md](docs/upstream-sync.md).

## Test your change

Add a focused regression for every fix. Use `ctest --test-dir out/native -N`
to list registered tests, then run the affected subset or the full suite:

```sh
ctest --test-dir out/native --output-on-failure --no-tests=error
ctest --test-dir out/native -R '^build-system-static$' --output-on-failure --no-tests=error
```

Use a separate output directory for sanitizer configurations with
`BUILD_TESTING=ON` and `WITH_STATIC=OFF`, then rebuild and run CTest for
each configuration:

```sh
cmake -S build -B out/asan -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTING=ON \
  -DWITH_STATIC=OFF -DWITH_ADDRSANITIZER=ON -DWITH_UNDEFSANITIZER=ON
cmake --build out/asan
ctest --test-dir out/asan --output-on-failure --no-tests=error
```

`WITH_THREADSANITIZER=ON` builds a separate race-check configuration, and
`WITH_LEAKSANITIZER=ON` builds a standalone leak-check configuration. Do not
use sanitizer builds for production traffic. Fuzz targets require Clang
with `WITH_FUZZERS=ON`, `BUILD_TESTING=ON`, `WITH_ADDRSANITIZER=ON`,
`WITH_UNDEFSANITIZER=ON` and `WITH_TORRENTS=ON`; see the
[testing guide](docs/testing.md) for corpora and [CI policy](docs/ci.md) for
workflow selection.

Interoperability and integration tests use isolated routers, fresh
identities and synthetic data; record each direction separately and do not
treat a skipped platform fixture as verified. Report the exact commands,
platform, compiler, cryptographic provider, revision and any remaining
coverage gap in the pull request. Remove private keys, tokens, local paths
and peer identifiers from logs before sharing them.

## Commits and pull requests

Submit focused pull requests against `main`. Keep mechanical formatting
separate from behavior changes. Use short imperative subjects in US English
and explain:

- the user-visible or compatibility impact;
- the root cause and alternatives considered;
- tests run and any coverage that remains unverified;
- migration, security or rollback considerations.

Include the smallest input that reproduces a bug and explain what the new
regression test checks. Update the relevant user guide and
[documentation index](docs/index.md) for user-visible changes. Do not commit
build outputs, unsanitized logs, credentials or third-party material you do
not have permission to redistribute.

## Review process

Maintainers review pull requests for correctness, security, architecture
fit, compatibility, tests and documentation. A review may request changes or
ask for additional platform validation. Keep discussions focused on the
change and respond to review comments in the pull request. Security-sensitive
changes may need private coordination; do not open a public pull request for
a suspected vulnerability.

## Licenses and provenance

The router, libraries, tools, Android application and project documentation
are distributed under BSD-3-Clause terms recorded in [LICENSE](LICENSE),
[docs/LICENSE](docs/LICENSE) and [NOTICE](NOTICE). Imported tools, artwork,
Android dependencies and bundled components retain their own notices and
terms. Preserve copyright and license headers, keep upstream provenance
records current and contribute only material you have the right to license.
See the [license page](docs/about/license.md) and
[file header policy](docs/file-headers.md) for details.

## AI-assisted contributions

All contributions are welcome, including AI-assisted changes. Disclosure is
optional; whether or not you disclose assistance, you remain responsible for
the correctness, licensing, testing and review of the submitted work. Do
not include private keys, credentials, live network data or unverified test
claims in code, commit messages or reports. Review generated changes
carefully and run the relevant build and tests before submitting.

## Security reporting

Do not report suspected vulnerabilities in public issues, pull requests or
comments. Use
[GitHub Private Vulnerability Reporting](https://github.com/daviduhden/openi2pd/security/advisories/new)
and follow the [security policy](SECURITY.md) and the repository policy in
[`.github/SECURITY.md`](.github/SECURITY.md). Ordinary bugs belong in the
public issue tracker.

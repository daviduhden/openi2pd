<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Supported platforms

OpenI2Pd distinguishes supported release targets, experimental source ports
and platforms that are explicitly blocked. A successful source build does not
imply a published package, service integration or runtime enforcement.

## Supported targets

| Platform | Toolchain and build | Notes |
|---|---|---|
| Linux | CMake 3.24+ with Ninja; GCC 13+ or Clang 17+; OpenSSL 3.0.2+ or LibreSSL 4.0+ | Primary build and CI target. Install services through the `Service` component or distribution packaging. Optional AppArmor profiles are opt-in. |
| OpenBSD | System Clang 17+ and LibreSSL 4.0+; Ninja; `bmake` may drive the POSIX make front-end | Uses `pledge`/`unveil`; base ncurses is used when it provides `wadd_wch`. No GNU make requirement. |
| Windows 10 or newer | MSVC 19.35+ with Visual Studio 2022 17.5+, or MSYS2 Clang64 | Win32 console/VT TUI over a named pipe; no ncurses requirement. Optional mail/IRC clients are statically reviewed and require manual Windows compilation/runtime validation. |
| Android 10+ (API 29+) | OpenJDK 25, Gradle 9.9.4, AGP 9.4.1, Android SDK 37, Build Tools 37.0.0, NDK 30.0.16248370 by default, CMake 4.1.2 | `arm64-v8a` and `x86_64`; Material 3 Views UI. Native dependencies require the `c++_shared` STL. |

The common build floor is C++23 (`std::jthread`, `std::span`, concepts,
`std::atomic_ref`, `std::filesystem`, `std::endian`/`std::byteswap`), CMake
3.24, Boost 1.74 (`program_options`; Boost 1.81 with `json`/`url` when
torrents are enabled), zlib 1.2.11 and, when enabled, MiniUPnPc 2.2.6/API 17.
See [dependencies](../dependencies.md) and the
[development guide](../development/README.md) for complete commands.

## Experimental source ports

FreeBSD, NetBSD and macOS can be built for development with
`-DI2PD_EXPERIMENTAL_UNIX=ON` and `-DI2PD_SERVICE_MANAGER=none`. They have no
release package and must not be represented as validated:

| Platform | Development support | Remaining limits |
|---|---|---|
| FreeBSD | Opt-in CMake path; Capsicum storage workers and an uninstalled rc.d template | Native amd64/arm64 builds, tests, install and upgrade evidence are pending. |
| NetBSD | Opt-in CMake path; `LOCAL_PEEREID` local peer checks | No enabled storage worker profile; native build and runtime evidence pending. |
| macOS | Opt-in CMake path; `getpeereid` local peer checks | No enabled storage worker profile or local sequenced-packet worker transport; dynamically linked system libraries required. Not a macOS package; the Linux-only Homebrew formula is separate. |

The experimental switch changes no supported-target requirement. Service
definitions and packaging status are tracked in the
[packaging compatibility matrix](../packaging/COMPATIBILITY.md) and the
[FreeBSD](../packaging/FREEBSD.md), [NetBSD](../packaging/NETBSD.md) and
[macOS](../packaging/MACOS.md) pages.

## Blocked and unsupported platforms

- **ReactOS:** an explicit experimental Win32 source gate
  (`-DI2PD_EXPERIMENTAL_REACTOS=ON`) is not a validated platform. Missing
  runtime capability probes fail closed.
- **FreeDOS:** configuration fails closed because the required C++23 runtime,
  networking, crypto provider and persistent ACL model are unavailable. The
  remote-client-only gate also fails closed until an authenticated remote
  backend exists.
- **Solaris and other unlisted systems:** rejected by the top-level CMake
  entry point. Use upstream i2pd for support outside OpenI2Pd's scope.

## Platform-specific feature boundaries

The [component compatibility matrix](../platforms/compatibility.md) lists the
Windows, ReactOS and FreeDOS states for the router, TUI, mail, IRC, providers,
IPC and storage. The [interoperability platform table](../interoperability/platforms.md)
records what each platform can validate for mixed-network tests. Optional
clients depend on shared adapters in
[platform capabilities](../architecture/platform-capabilities.md); probes
describe availability and never grant authority by themselves.

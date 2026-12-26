<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperability platforms.
-->

# Platforms

| Platform | Native state | Interoperability boundary |
|---|---|---|
| Linux | Primary CI/build target, OpenSSL 3.x/4.x branches | Full router/client/tools/Android JNI host. See the packaging matrix |
| OpenBSD | Clang/libc++/LibreSSL, pledge/unveil | Check per-process promises and storage worker limits |
| Windows | MSVC/MSYS2, Named Pipes, restricted tokens | Check pipe permissions and worker startup |
| Android | Java 25, Material 3, JNI, AIDL, SAF | Processes sharing a UID have limited isolation |
| macOS | Source and packaging review | Check target CPU and crypto provider |
| FreeBSD/Guix/Nix | Packaging tracks | Check installed paths and service users |

Java 2.14.1 interoperability is platform-independent at the wire level.
Platform-specific crypto provider and sandbox behavior still require
per-platform validation. See
[packaging compatibility](../packaging/COMPATIBILITY.md).

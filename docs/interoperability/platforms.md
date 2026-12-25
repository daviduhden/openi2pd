<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperability platforms.
-->

# Platforms

| Platform | Native state | Interoperability boundary |
|---|---|---|
| Linux | Primary CI/build target; OpenSSL 3.x/4.x branches | Full router/client/tools/Android JNI host; packaging matrix |
| OpenBSD | First-class; Clang/libc++/LibreSSL; pledge/unveil | No `exec`/`error` pledge promises; storage worker limits documented |
| Windows | MSVC/MSYS2; Named Pipes, restricted tokens | Manual Windows documentation; residual WIN items tracked |
| Android | Java 25, Material 3, JNI, AIDL, SAF | Same UID boundary; not claimed as privilege separation |
| macOS | Source portability audit only | No validated bottle or runtime evidence |
| FreeBSD/Guix/Nix | Packaging tracks | Pending manuals/packages validation |

Java 2.14.1 interoperability is platform-independent at the wire level;
platform-specific crypto provider and sandbox behavior still requires
per-platform validation. See
[packaging compatibility](../packaging/COMPATIBILITY.md) and
[platforms](../parity/platforms.md).

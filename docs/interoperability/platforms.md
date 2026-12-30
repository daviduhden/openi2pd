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
| Windows | MSVC/MSYS2, Named Pipes, restricted tokens, bounded 8-client TUI pipe; optional native mail/IRC statically reviewed | Check pipe permissions, private DACLs/reparse, worker startup and manual client validation; OpenPGP currently in-process |
| ReactOS | Experimental Win32 compatibility gate only; not validated | Missing API/ACL/container probes fail closed; see [ReactOS](../platforms/reactos.md) |
| FreeDOS | Blocked; no toolchain/artifact | Remote-backend-required design only; see [FreeDOS](../platforms/freedos.md) |
| Android | Java 25, Material 3, JNI, AIDL, SAF | Processes sharing a UID have limited isolation |
| macOS | Source and packaging review | Check target CPU and crypto provider |
| FreeBSD/Guix/Nix | Packaging tracks | Check installed paths and service users |

Java 2.14.1 interoperability is platform-independent at the wire level.
Platform-specific crypto provider and sandbox behavior still require
per-platform validation. See
[packaging compatibility](../packaging/COMPATIBILITY.md).

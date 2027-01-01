<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: interoperability platforms.
-->

# Platforms

| Platform | Native state | Interoperability boundary |
|---|---|---|
| Linux | Primary CI/build target, OpenSSL 3.x/4.x branches | Full router/client/tools/Android JNI host. See the packaging matrix |
| OpenBSD | Clang/libc++/LibreSSL, pledge/unveil | Check per-process promises and storage worker limits. Optional desktop mail/IRC are source targets, require pkgconf/libotr/libgcrypt/GPGME when selected, and are not compiled by the current default OpenBSD workflow; OpenPGP `closefrom(3)` helper path is static-reviewed only |
| Windows | MSVC/MSYS2, Named Pipes, restricted tokens, bounded 8-client TUI pipe; optional native mail/IRC statically reviewed | Check pipe permissions, private DACLs/reparse, worker startup and manual client validation; OpenPGP currently in-process |
| ReactOS | Experimental Win32 compatibility gate only; not validated | Missing API/ACL/container probes fail closed; see [ReactOS](../platforms/reactos.md) |
| FreeDOS | Blocked; no toolchain/artifact | Remote-backend-required design only; see [FreeDOS](../platforms/freedos.md) |
| Android | Java 25, Material 3, JNI, AIDL, SAF | Processes sharing a UID have limited isolation. Optional mail uses transient tunnel keys and session-only drafts/cache, with safe HTML projection and Reply All; optional IRC has no OTR provider, multi-network or background session. No current-device mixed-peer/SAF validation is recorded. |
| macOS | Source and packaging review | Check target CPU and crypto provider |
| FreeBSD/Guix/Nix | Packaging tracks | Check installed paths and service users |

Java 2.14.1 interoperability is platform-independent at the wire level.
Platform-specific crypto provider and sandbox behavior still require
per-platform validation. Checked-in parser fixtures remain historical
2.13.0 corpus evidence and do not validate the current source or the 2.14.1
target; see [validation](validation.md#current-target-and-fixture-statuses)
and pending mixed-role rows in the [parity register](../compatibility/known-limitations.md).
See [packaging compatibility](../packaging/COMPATIBILITY.md).

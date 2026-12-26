<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity platforms.
-->

# Platform parity status

Platform support requires both functional parity and platform-native
distribution/service integration. See `docs/packaging/COMPATIBILITY.md`
for the package-level matrix and validation statuses.

| Platform | Build | Tests | Privilege/isolation | Packaging | Current evidence |
|---|---|---|---|---|---|
| Linux (glibc, OpenSSL 3.x/4.x) | Static | Manual CI | Landlock/seccomp/capabilities, workers | deb, rpm, pacman, Gentoo/Nix/NixOS/Guix templates, AppArmor/SELinux | Historical 4.1.0 matrix; current changes and new templates pending CI |
| OpenBSD (amd64) | Static | Manual CI | pledge/unveil, imsg, rc.d | port template | Priority platform; pending CI after current changes |
| Windows (MSVC/MinGW) | Static | Manual CI | Named Pipe, tokens, Job Objects | ZIP/Inno Setup installer contract + compiled CHM | Historical 4.1.0 matrix; installer/upgrade/current-tree validation pending CI |
| Android | Static | Manual CI | same-UID router/storage processes, SAF, Binder, seccomp | APK | Historical 4.1.0 matrix; pending current CI/device UI |
| macOS | Blocked (CMake rejects Darwin) | Pending | launchd/UNIX IPC and sandbox design pending | Homebrew tap (Linux only); no macOS recipe | No macOS support claim; see [macOS portability status](../../../docs/packaging/MACOS.md) |
| FreeBSD and other BSD | Blocked (CMake rejects FreeBSD) | Pending | rc.d and jail/sandbox design pending | None; no FreeBSD recipe | No support claim; see [FreeBSD portability status](../../../docs/packaging/FREEBSD.md) |

macOS and FreeBSD source portability remains blocked by the CMake platform
gate and the missing launchd/rc.d, account/path and sandbox designs; until
those audits and manual builds pass, Homebrew remains Linux-only and no
macOS or FreeBSD compatibility is claimed. The local Gentoo/Nix/NixOS/GNU
Guix templates and Windows packaging contract are **Implemented / static**,
**Pending CI compilation** and **Pending CI tests**; see the
[packaging compatibility matrix](../../../docs/packaging/COMPATIBILITY.md) and
[Windows packaging contract](../../../docs/packaging/WINDOWS.md).

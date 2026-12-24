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
| Linux (glibc, OpenSSL 3.x/4.x) | Static | Manual CI | Landlock/seccomp/capabilities, workers | deb, rpm, pacman, AppArmor/SELinux | Historical 4.1.0 matrix; current changes pending CI |
| OpenBSD (amd64) | Static | Manual CI | pledge/unveil, imsg, rc.d | port template | Priority platform; pending CI after current changes |
| Windows (MSVC/MinGW) | Static | Manual CI | Named Pipe, tokens, Job Objects | installer/zip | Historical 4.1.0 matrix; pending CI after current changes |
| Android | Static | Manual CI | same-UID router/storage processes, SAF, Binder, seccomp | APK | Historical 4.1.0 matrix; pending current CI/device UI |
| macOS | Under audit | Pending | launchd/UNIX IPC and sandbox design pending | Homebrew tap (Linux currently) | No validated macOS claim |
| FreeBSD and other BSD | Pending research | Pending | rc.d and jail/sandbox design pending | None | No support claim |

macOS source portability is under investigation in the packaging
program; until the CMake/source audit and a manual macOS build pass,
Homebrew remains Linux-only and no macOS compatibility is claimed.

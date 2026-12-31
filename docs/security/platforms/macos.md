<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: macOS security.

Documents macOS platform isolation.

-->

# macOS security and isolation

macOS support remains an experimental source/launcher boundary without a
validated production package, App Sandbox/XPC worker split or macOS
Homebrew formula/bottle (the existing project Homebrew formula is
Linux-only). The project keeps public APIs and Apple Silicon/Intel source
portability while avoiding private, obsolete or incompatible APIs. Any
future production launcher should use public App Sandbox entitlements,
launchd job limits and XPC or authenticated UNIX sockets with least
privilege; those mechanisms must fail closed until native validation
exists.

No macOS worker sandbox is claimed by the current tree. Native Keychain
credential protection is not implemented or claimed; the capability matrix
reports credential protection and privilege separation as
`BLOCKED_BY_PLATFORM`, and mail/IRC secrets remain memory-only. POSIX
persistence uses the shared directory-sync policy so unsupported directory
`fsync` results on macOS/filesystems do not reverse an already completed
namespace change, while file durability and other errors stay strict. The
optional terminal client uses authenticated local sockets, and native
crypto uses the maintained OpenSSL/LibreSSL build selected by CMake.

Host evaluation, sandbox/XPC implementation and packaging evidence are
pending manual validation; source builds alone do not establish an
enforcement boundary. See [limitations](../limitations.md) and
[process capabilities](../process-capabilities.md).

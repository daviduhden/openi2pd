<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->
# Windows optional applications reference

Use with `SKILL.md`. Status is source/static only until a manual Windows run
records exact evidence.

| Surface | Source | Contract |
|---|---|---|
| Terminal | `tui/TerminalWin32.cpp`, `tui/TerminalInput.h`, `tui/TerminalText.h` | Attached console, VT output, UTF-16 input, no PDCurses; shared Default/Vi/Emacs editors |
| Route admission | `applications/RouteGuard.cpp`, `tui/TuiClientWin32.cpp` | `APP-ROUTE` before and after loopback connect; explicit external trust only |
| TUI pipe | `daemon/TuiServerWin32.cpp`, `tui/TuiWin32Ipc.*` | Derived local pipe, protected DACL, `PIPE_REJECT_REMOTE_CLIENTS`, bounded 8 workers, first-instance guard |
| Socket | `applications/LocalSocket.cpp` | Nonblocking non-inheritable IPv4 loopback only; absolute deadline; Winsock/POSIX |
| Private storage | `applications/PrivateStorage.cpp`, `mail/StoreAttachments.h` | Fixed local drive, pinned non-reparse ancestors, no UNC/device/ADS names, persistent ACLs, protected directory DACL owned by user and limited to user/SYSTEM (existing dirs may include Administrators) and user/SYSTEM files, atomic create/replace, stale lock recovery, cleanse failures |
| Console | `applications/ConsoleRuntime.cpp` | UTF-8 `CommandLineToArgvW`, console control handler, codepage restoration, POSIX rlimit/signal equivalent |
| Credentials | `applications/CredentialStore.cpp` | DPAPI CurrentUser + Credential Manager adapters; explicit only, no automatic sharing |
| Capabilities | `applications/PlatformCapabilities.cpp` | All-exports probes with system DLL search; closed status matrix; missing APIs fail closed |
| OTR | `irc/Otr.cpp`, `applications/PrivateStorage.cpp` | Dynamic libotr 4.1.1+/libgcrypt and same UCRT required (packager-verified; CMake does not inspect linkage/CRT), protected profile + `.openi2pd.lock`; no plaintext fallback |
| OpenPGP | `mail/GpgmeProvider.cpp`, `mail/OpenPgpWorkerWin32.cpp` | GPGME 2.3.1+, offline/no pinentry, private account home, explicit fingerprints; currently in-process pending helper isolation |
| Build | `build/CMakeLists.txt`, `tests/CMakeLists.txt` | `i2pd_application_support`/`ipc`; no router archives in clients; optional provider targets fail closed when absent |

Validation expectations: manual Windows build (MSVC/MSYS2), ACL/reparse/hardlink
negative cases, Unicode paths, console resize/paste, pipe concurrency,
provider DLL/licence closure and no secret output. Packaging of optional
clients/provider DLLs is not yet implemented in the release helper.

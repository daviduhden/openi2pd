<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Windows platform support

Windows 10 or newer on x86-64 is the maintained release platform for the
router and `i2pd-tui.exe`. The optional native Windows mail, IRC, OTR and
OpenPGP paths added to this source tree are **source reviewed only**
(`STATICALLY_REVIEWED`) and require authorized manual Windows CI and
interactive validation before any packaging or compatibility claim. See the
[component matrix](compatibility.md) for the exact per-component state.

Windows icons and visible labels derive from the canonical OpenI2Pd assets:
`Win32/openi2pd.ico`, Start menu names and the installer contract are described
in [Windows packaging](../packaging/WINDOWS.md) and the
[brand guidelines](../design/BRAND-GUIDELINES.md#desktop-windows-and-packaging).
Keep the frozen installer directory, AppID and `setup_open-i2pd_v...` prefix
unchanged while using the exact `OpenI2Pd` product display name.

## Shared application infrastructure

Optional Windows clients are separate console executables. They never link
the router archives or an embedded JVM. They reuse:

- `tui/TerminalWin32.cpp` behind `tui/Terminal.h` for VT output and native
  Win32/UTF-16 input; there is no ncurses or PDCurses dependency.
- `tui/TuiClientWin32.cpp` and `tui/TuiWin32Ipc.cpp` for the protected local
  named pipe, server image and token checks.
- `applications/RouteGuard.cpp` for the two `APP-ROUTE` listener-generation
  checks before and after loopback connect.
- `applications/LocalSocket.cpp` for nonblocking, non-inheritable IPv4
  loopback sockets with one absolute deadline.
- `applications/PrivateStorage.cpp` for pinned non-reparse ancestors on a
  fixed local drive, protected owner-restricted DACLs, persistent ACLs,
  single-link checks and atomic create/replace publication. Intermediate
  system ancestors are pinned and reparse-checked under their existing
  platform ACLs, not re-ACLed; choose paths under trusted parents.
- `applications/ConsoleRuntime.cpp` for UTF-8 command-line conversion,
  console control handling and console state restoration.
- `applications/PlatformCapabilities.cpp` for fail-closed API probes and the
  documented component states.

The Windows TUI named-pipe listener is bounded to eight concurrent clients so
an open `i2pd-tui.exe` or several IRC route checks do not monopolize the one
listener. The DACL, `PIPE_REJECT_REMOTE_CLIENTS`, per-connection deadlines and
request limits are unchanged.

## Desktop session shutdown

The `i2pd.exe` desktop window procedure answers `WM_QUERYENDSESSION` with
`TRUE`, because another application can still cancel the request and the
router must not tear down a session that keeps running. A committed
`WM_ENDSESSION` (`wParam != 0`) calls `Daemon.RequestImmediateShutdown()`,
closes the owner window and lets `RunWin32App()` return to the single ordered
`Daemon.stop()` call in the shared entry point so state is drained and flushed
once. A canceled session end (`wParam == FALSE`) and duplicate committed
notifications do not request another close. `DesktopSessionEnd` captures the
allowed-query and single-close contract and is exercised by
`test-win32-shutdown-deadline`; Windows desktop logoff/shutdown runtime
validation remains pending manual CI.

## Native mail and IRC

Build the optional clients with:

```powershell
cmake -S build -B build-output -G Ninja `
  -DI2PD_BUILD_MAIL=ON -DI2PD_BUILD_IRC=ON
cmake --build build-output --parallel
```

The plain clients use `mail/main.cpp` and `irc/main.cpp` with the shared
Windows terminal, route guard and transport code. Paths must be
drive-qualified local paths; special device names, device namespace prefixes,
alternate data streams, trailing dots/spaces and UNC paths are refused for
private roots. Private attachments, saved drafts, OpenPGP homes and OTR
profiles require an NTFS fixed local volume with persistent ACLs and a
directory with a protected DACL owned by the current user and limiting access
to that user and SYSTEM; an existing protected directory may also include
built-in Administrators, which the validator permits only for directories.
Created files use protected owner/SYSTEM ACLs. Commands and files are
described in the [Windows mail guide](../user-guide/mail/windows.md) and
[Windows IRC guide](../user-guide/irc/windows.md).

## Optional providers

### OTR

`-DI2PD_WITH_OTR=ON` enables the same libotr 4.1.1+ v3 adapter when a
dynamic same-toolchain provider is available. MSYS2 packages provide
`libotr`/`libgcrypt`; MSVC/other prefixes may provide the same headers and
import libraries. The provider must use the same UCRT runtime as the client.
The current CMake discovery does not inspect import-table linkage or CRT
family, so the packager must verify that the selected provider is dynamic
and same-UCRT before distribution; static linking and mixed CRT families are
unsupported. Without a provider, protected private messages remain
unavailable and never fall back to plaintext. The profile lock uses a delete-on-close `.openi2pd.lock` while the
provider is open; `identity.key` remains create-only and `verified` is
replaced atomically only after the previous list matches.

### OpenPGP

`-DI2PD_WITH_OPENPGP=ON` discovers GPGME 2.3.1+ (pkg-config or a supplied
prefix/header/library). The Windows build currently binds the offline local
provider inside the standalone `i2pd-mail.exe` process rather than a separate
helper process. This is weaker process isolation than the POSIX helper:
private-key operations share the mail process address space. It keeps
offline mode, pinentry refusal, no private-key export, bounded payloads,
private account homes and explicit fingerprint selection, and refuses
`--openpgp` when the provider is unavailable. A future reviewed Windows helper
process is required before claiming parity with the POSIX provider boundary.

## Security limits and pending validation

- `CredentialStore` exposes DPAPI (CurrentUser) and Windows Credential Manager
  adapters; mail and IRC currently keep account passwords ephemeral and do not
  write them to disk or logs. The router and optional applications do not
  automatically share credentials.
- The Windows TUI and optional clients run under the invoking account. A
  service running as another account requires matching local pipe/file ACL
  access or an explicitly checked desktop account; never broaden the pipe
  DACL to Everyone.
- AppContainer/LPAC, restricted-token worker startup, Job Objects and
  persistent ACLs are probed at runtime for the capability report; callers
  and `privsep/WindowsIsolation.cpp` still enforce their own direct checks.
  Missing APIs fail closed; ReactOS behavior is tracked separately in the
  [ReactOS page](reactos.md).
- No current revision claims Windows runtime validation for the new clients,
  providers, installer payload or interactive console behavior. The exact
  pending cases are listed in the [pending validation register](../compatibility/known-limitations.md).

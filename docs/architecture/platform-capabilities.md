<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Platform capability boundary

Optional clients and experimental ports share narrow platform interfaces
rather than scattering unchecked `#ifdef` blocks through protocol logic.
Capability probes describe available mechanisms; they are not an enforcement
claim. A missing capability refuses the operation or keeps the component
unavailable.

| Existing interface | Implementation | Owner / limits |
|---|---|---|
| `tui/Terminal.h` | `TerminalUnix.cpp` (ncursesw) / `TerminalWin32.cpp` (Win32 VT) | Presentation only; single console thread |
| `applications/RouteGuard.*` | `applications/RouteGuard.cpp` with `tui/TuiClient.cpp` / `TuiClientWin32.cpp` transport | Two `APP-ROUTE` checks around loopback connect; local listener only |
| `applications/LocalSocket.*` | POSIX sockets / Winsock2 | Nonblocking, non-inheritable IPv4 loopback; one absolute deadline; no resolver |
| `applications/PrivateStorage.*` | pinned POSIX descriptors / Win32 DACL handles | Owner-only private roots, no-follow/reparse rejection, atomic create/replace, cleanse on failure |
| `applications/ConsoleRuntime.*` | POSIX signal/rlimit / Win32 console handler + UTF-8 args | Process startup and restoration before terminal init |
| `applications/CredentialStore.*` | POSIX `Unavailable` / Windows DPAPI + Credential Manager | Explicit local secret adapter; no automatic credential sharing |
| `applications/PlatformCapabilities.*` | Compile-time family + runtime export probes | Closed availability vocabulary; missing APIs fail closed |
| `daemon/TuiServer*.cpp` | AF_UNIX peer-UID / named-pipe SID+session | Bounded local IPC; Windows serves up to eight clients |

Windows capability probes resolve documented exports with
`LoadLibraryExW(..., LOAD_LIBRARY_SEARCH_SYSTEM32)` and require all APIs in a
group; an export or version alone never marks LPAC, COM or isolation
available. ReactOS uses the same runtime probes and the Win32 backend behind
an explicit experimental option. FreeDOS is blocked by platform/runtime and
cannot reuse local IPC remotely.

The Windows OpenPGP binding in this tree runs inside standalone `i2pd-mail.exe`
with the same offline, no-passphrase, account-home and payload checks but
without the POSIX helper process boundary. That difference is intentionally
recorded as a remaining isolation limitation, not hidden as parity. OTR
remains a separate optional provider inside `i2pd-irc.exe`; libotr/libgcrypt
are never linked into the router, TUI, Android JNI or mail. See the
[component matrix](../platforms/compatibility.md) and
[architecture decisions](README.md).

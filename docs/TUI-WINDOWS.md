<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: TUI WINDOWS.

Documents project documentation.

-->

# TUI on Windows

For interactive use, start `i2pd-tui.exe` in an attached desktop
console on the router host.
For a router using the default Windows service directory, try the
following from an authorized account.

```powershell
i2pd-tui.exe --service
```

For [one request and its exit code](user-guide/command-line.md), run
`i2pd-tui.exe --service --query status --json` and check
`$LASTEXITCODE` in PowerShell. This mode skips full-screen setup.
It still requires access to the named pipe.

Omit `--service` for a router using your personal data directory.
Check `i2pd-tui.exe --help` for the options available in your build.
For a fresh session with the default keyboard profile, add
`--no-preferences --keymap default`. Press F1 for shortcuts, F2 for
preferences and F10 to leave the client. The router continues running.

See the [terminal guide](user-guide/tui/README.md) for all profiles
and [endpoint selection](user-guide/tui/getting-started.md#choose-the-endpoint)
for a custom configuration. The
[4.2.0 release record](releases/4.2.0.md#release-evidence) identifies
the Windows build for that release. Interactive rendering and access
between service and desktop accounts require [separate checks](#verification).

## Design

`i2pd-tui` runs in a separate process. Both terminal backends link
`libi2pdlang` for translations. The client communicates with the router
over a bounded local protocol without linking the router or client
service libraries.

```text
┌──────────────────────┐                      ┌──────────────────────────┐
│ i2pd-tui             │  local IPC transport │ i2p::tui server thread   │
│ shared views/keys    │ ───────────────────> │ request validation       │
│ platform terminal    │ <─────────────────── │ snapshots / log ring     │
└──────────────────────┘   framed text        └────────────┬─────────────┘
                                                           │ bounded reads
                                                           │ + typed atomics
                                                 ┌─────────▼──────────┐
                                                 │ router subsystems  │
                                                 └────────────────────┘
```

| Concern | Shared | Unix | Windows |
|---|---|---|---|
| Views, navigation and refresh | `tui/main.cpp`, `tui/Navigation.h`, `tui/Presentation.h`, `tui/SnapshotChannel.h` | — | — |
| Commands and editing | `tui/Commands.h`, `tui/Keymap.h`, `tui/LineEditor.h`, `tui/TerminalInput.h` | — | — |
| Options and private settings | `tui/ConsoleOptions.h`, `tui/Preferences.h`, `tui/PreferenceStore.cpp` | user home | local application data |
| Semantic terminal attributes | `tui/Theme.h` | ncursesw roles | Win32/VT attributes |
| Wire format and limits | `libi2pd/TuiProtocol.h` | same | same |
| Terminal setup/input/output | — | `tui/TerminalUnix.cpp` | `tui/TerminalWin32.cpp` |
| UTF-8 decoding and display | `tui/TerminalText.h` | locale `wcwidth` | built-in width table |
| Client transport | — | `tui/TuiClient.cpp` | `tui/TuiClientWin32.cpp` |
| Transport plumbing | — | — | `tui/TuiWin32Ipc.cpp/.h` |
| Snapshot collection and dispatch | `daemon/TuiServerCommon.cpp/.h` | same | same |
| Listener and peer policy | — | `daemon/TuiServer.cpp` | `daemon/TuiServerWin32.cpp` |

The build never selects `TuiServer.cpp`, `TuiClient.cpp` or
`TerminalUnix.cpp` on Windows, and never selects the Win32 files on Unix. The
Windows TUI does not use Curses, PDCurses or an HTML/JavaScript console.

## Unix backend

- `TerminalUnix.cpp` owns ncursesw initialization, resize handling and input.
- `tui/Theme.h` selects 8, 16, 256 or direct colors according to terminal
  capabilities and available color pairs. Monochrome is also available.
- `daemon/TuiServer.cpp` creates an `AF_UNIX` stream socket, normally
  `<datadir>/i2pd-tui.sock`, mode `0600`.
- The daemon checks `SO_PEERCRED` on Linux and `getpeereid()` on OpenBSD,
  FreeBSD, NetBSD and macOS. It rejects a different effective UID.
- The OpenBSD `unveil` rules cover the socket path with `rwc`.

## Windows backend

### Terminal

`TerminalWin32.cpp` requires console handles on standard input and output
and virtual terminal (VT) processing on output. It enters the alternate
screen, buffers cells and writes changed text with `WriteConsoleW`.
Use `--watch-progress` for redirected progress output.

The client requests VT input and falls back to native console events.
It disables Quick Edit while active. On normal exit it leaves the
alternate screen and attempts to restore the saved console modes.
It requests bracketed paste only with VT input. A terminal may still
deliver pasted text as keystrokes, including Enter. Paste only trusted
single-line values into suitable text fields.

Mouse input is optional. Enable it with `--mouse` or `:mouse` and turn
it off with `--no-mouse` or `:set nomouse`. The client accepts native
mouse records and VT reports. Click to select, double-click to activate
and use the vertical wheel to scroll. Confirm changes with the keyboard.
See [keys, mouse and paste](user-guide/tui/terminal-compatibility.md)
for limitations and alternatives.

### Text measurement

`Put(text, limit)` in `Terminal.h` measures the limit in terminal columns.
The layout and both backends use `tui/TerminalText.h` to decode UTF-8
and replace invalid input and unsafe controls for display. Unix consults
the locale's character widths. Windows uses a built-in table for wide
characters and combining marks. Fonts and console renderers may still
disagree about the width of combined characters or emoji. Select a font
with the glyphs you need. The `--ascii` option can help diagnose missing
glyphs, but distinct names may then look alike.

### IPC transport

The Windows transport uses a **local named pipe** with this name pattern.

```
\\.\pipe\openi2pd-tui-<16 lowercase hex digits>
```

Both `i2pd.exe` (server) and `i2pd-tui.exe` (client) derive the name from the
same logical endpoint. This is the `[tui]` socket when set, otherwise
`<datadir>/i2pd-tui.sock`. `tui/TuiWin32Ipc.cpp` normalizes separators and
ASCII case, hashes the normalized bytes with 64-bit FNV-1a and formats the
16-digit suffix. A caller-supplied `\\.\pipe\...` value also goes through
this conversion for the TUI executable. Give `--socket` the configured
endpoint. The optional mail and IRC clients share the derived pipe but
require a drive-qualified local endpoint path and reject UNC/device forms.
The resulting name is predictable. Access control comes from the pipe
permissions.

Request/response framing, escaping, version rejection and record limits are
shared with Unix through `libi2pd/TuiProtocol.h`. Both listeners use
`TuiServerCommon` for snapshot collection.

### Authorization policy

The Windows listener in `TuiServerWin32.cpp` enforces these rules.

1. **Explicit protected DACL.** The daemon reads its own process token and
   grants `FILE_ALL_ACCESS` only to that user SID, local `SYSTEM` and the
   built-in Administrators group. The descriptor sets `SE_DACL_PROTECTED` so
   parent-directory inheritance cannot broaden it. A `NULL` DACL (everyone)
   is never used.
2. **No remote clients.** The pipe is created with
   `PIPE_REJECT_REMOTE_CLIENTS`.
3. **Bounded local instances.** The first live instance uses
   `FILE_FLAG_FIRST_PIPE_INSTANCE`, so a pre-existing name owned by another
   process makes creation fail. The server keeps a fixed pool of at most
   eight local pipe instances/workers. A complete loss of the name retries
   with increasing delays and the first-instance guard.
4. **Trust boundary.** The DACL admits the daemon user, SYSTEM and
   Administrators to the local pipe. Another process holding those rights is
   inside the local trust boundary; the server-image/token check is defense
   in depth, not isolation from a same-user or administrator process.
5. **Bounded I/O.** The server limits request sizes, response payloads
   and time spent waiting for input and output. A connection lasts at
   most 30 minutes or 4,096 requests. A long-running console can reconnect.
6. **No impersonation.** The daemon handles requests under its own
   account. It does not call `ImpersonateNamedPipeClient`.

The client also checks the server before sending a request. It requires
the server executable name `i2pd.exe`. The process must run as the
client's user or `LocalSystem`, or pass the server token check for
membership in the built-in Administrators group. That check uses the
server's membership, even when the client is an administrator. A failed
identity check prevents the connection.

The name check cannot establish which binary is running. Keep the
router account, executable and data directory private. A compromised
account may already have access to the router's keys and configuration.

### Service versus interactive TUI

Run `i2pd.exe` as the service and `i2pd-tui.exe` in a desktop session.
Use the daemon's account or an authorized administrative session.
For example, the default pipe permissions for a service running as
`LocalSystem` exclude an unrelated standard desktop account. Keep the
pipe access list restricted. Do not register the client as a service.

In user mode, `i2pd.conf` next to the executable selects that directory.
Otherwise the default is `%APPDATA%\i2pd`. The `--service` option selects
`%PROGRAMDATA%\i2pd` as the initial directory. It grants no permissions.
If the service uses a custom location, match it with `--datadir`,
`--conf` or an explicit `--socket` endpoint.

The client keeps its own [private settings](user-guide/tui/customization.md#file-locations)
under `%LOCALAPPDATA%` for the desktop account. Its file permissions
are separate from the pipe permissions. It does not read `router.keys`.

Exiting the terminal leaves the router running. An authorized immediate
shutdown request tells the host to leave its run loop. It can arrive
while the desktop is idle. A successful request acknowledges the intent
to stop. Check that the process exited or query the service before
restarting it. A failed final write can still make shutdown unsuccessful.
The tray menu handles its own graceful countdown. The runtime command
for a supervised restart requires a compatible service manager.

In service mode the [Windows control handler](https://learn.microsoft.com/en-us/windows/win32/services/service-control-handler-function)
posts a request to the service thread. That thread drains the router and
reports the final [service status](https://learn.microsoft.com/en-us/windows/win32/api/winsvc/nf-winsvc-setservicestatus).
An SCM stop, an internal health stop and an authorized immediate stop
share this path. Windows does not need a tray window to run the service.

## Wire protocol and limits

The [TUI IPC reference](tui-ipc.md#wire-protocol-version-1) defines
the `I2PDTUI/1` requests, length-prefixed responses and parser limits
for both platforms. A request line is limited to 4,096 bytes, a response
header to 128 bytes and a payload to 256 KiB.

The client reads snapshots and can issue typed administrative and
[torrent requests](torrent/ipc.md). The daemon dispatches these to the
responsible service. Some [shortcuts](user-guide/tui/default-keybindings.md)
act immediately. Others require a preview, confirmation or typed phrase.
Review the current selection and the scope of the operation first.
The pipe DACL controls access to both snapshots and administration.

## Build and install

### Unix

```sh
cmake -S build -B build-output -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DI2PD_BUILD_TUI=ON
cmake --build build-output --parallel --target i2pd i2pd-tui
sudo cmake --install build-output --prefix /usr
```

`I2PD_BUILD_TUI=ON` is the default. On Unix, missing ncursesw is a
configuration error while `I2PD_TUI_REQUIRED=ON` (the default). Pass
`-DI2PD_TUI_REQUIRED=OFF` or `-DI2PD_BUILD_TUI=OFF` to build without
`i2pd-tui`. The router itself is unaffected.

### Windows with MSYS2 / Clang64

The maintained manual workflow uses this path because the MSYS2 packages
provide Boost, OpenSSL, zlib and MiniUPnPc:

```sh
cmake -S build -B build-output -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build-output --parallel --target i2pd i2pd-tui
```

No Curses package is required on Windows.

### Windows with MSVC

Use CMake 3.24 or newer and Visual Studio 2022 17.5 (MSVC 19.35) or newer.
Dependencies may come from vcpkg, a system prefix or a package manager.
The native CI job uses the runner's vcpkg to build dependencies.

```powershell
cmake -S build -B build-msvc -G "Visual Studio 17 2022" -A x64 `
  -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build-msvc --config Release --parallel --target i2pd i2pd-tui
ctest --test-dir build-msvc -C Release --output-on-failure
```

Torrents are enabled by default. `-DWITH_TORRENTS=OFF -DWITH_UPNP=OFF` remains
valid for a reduced TUI/API smoke build. The full feature build needs
Boost.JSON/URL and MiniUPnPc.

### Installation

`cmake --install` uses these locations.

- Unix: `${CMAKE_INSTALL_BINDIR}/i2pd-tui`
- Windows: `${CMAKE_INSTALL_BINDIR}/i2pd-tui.exe`

Runtime DLLs are supplied by the selected toolchain/package manager. The build
does not download anything at install or run time. Configuration and data paths
are unchanged (`i2pd.conf`, `tunnels.conf`, `i2pd-tui.sock` on Unix).
Windows derives the pipe name from the configured local endpoint.

## Supported terminals

Use Windows Terminal or Windows Console Host (`conhost.exe`) with VT
processing enabled. Integrated terminals need to expose console handles
and support VT output. A legacy console without VT support can still run
the headless router.

Start at 80 columns by 24 rows or larger. Below 40 by 6 the console
suspends prompts. Some forms need a larger window to show the full
review. The Windows backend uses 256 colors when VT output succeeds and
enables 24-bit color only when `COLORTERM` advertises `truecolor` or
`24bit`, or Windows Terminal sets `WT_SESSION`. It cannot detect a host
limited to 16 colors. Try `--theme mono` or
a nonempty `NO_COLOR` environment variable if text becomes hard to read.
See [themes and layout](user-guide/tui/themes.md).

## Limitations

- The Windows transport is local-only. There is no TCP, HTTP, WebSocket or
  browser UI for the TUI.
- The named pipe serves at most eight concurrent local clients. A further
  client waits for a free instance and eventually reports
  `connect: timed out waiting for the local IPC endpoint` if all slots stay
  occupied. Optional mail/IRC route checks reuse the same protected endpoint.
- There is no graphical file picker. A file path submitted to the router
  is subject to the daemon's path policy and account permissions.
- Terminal resize, reconnect and long-running log streaming still need
  interactive validation on Windows.
- The TUI does not read private keys, NTCP2/SSU2 static keys or ratchet state.
- Treat snapshots as observations. State can change between refreshes.
  Separate ThreadSanitizer validation remains pending.
- The console makes no Windows firewall, AppContainer, restricted-token
  or Job Object isolation claim.

## Troubleshooting

| Symptom | Likely cause | Check |
|---|---|---|
| `Access is denied` when starting the TUI | The account cannot open the pipe or inspect the server | Check the service identity and desktop account against the [authorization policy](#authorization-policy) |
| Unexpected server image or token verification failure | A different process owns the pipe, the executable was renamed or the server identity cannot be verified | Stop using that endpoint and verify the installed daemon and account before reconnecting |
| `The system cannot find the file specified` | Router not running, TUI pipe disabled, or data-directory scope differs | Start `i2pd.exe`, confirm `tui.enabled`, pass the same data directory/configuration |
| `connect: timed out waiting for the local IPC endpoint` | Router absent, pipe disabled, or all eight bounded local client slots are in use | Close an idle client or watcher and check the router listener |
| Private settings unavailable | Profile storage, ownership or access list was rejected | Try `--no-preferences` and check [file permissions](user-guide/tui/customization.md#file-locations) |
| Garbled text or missing colors | VT support, font coverage or palette differs from expectations | Use Windows Terminal with a Unicode font and try `--ascii --theme mono` |
| Alt shortcuts insert text | The keyboard layout uses AltGr | In Emacs use Esc followed by the letter |
| TUI redraws incorrectly after resize | Window dimensions or glyph widths changed | Enlarge the window and record the terminal and Windows build for a report |
| Router keeps running after the TUI exits | The client is a separate process | Use an explicit [router shutdown action](user-guide/tui/default-keybindings.md) only if you intend to stop routing |

For input, recovery and reporting advice, see
[troubleshooting](user-guide/tui/troubleshooting.md).

## Verification

The following checks are **pending validation** for the current client.
Confirm the revision, toolchain and actual test results in manual CI.

| Area | Test coverage to review |
|---|---|
| Rendering and key handling | `test-tui-terminal`, `test-tui-line-editor`, `test-tui-workspace`, `test-tui-navigation` |
| Private files and background updates | `test-tui-preference-store`, `test-tui-snapshot-channel` |
| Framing, endpoint naming and Win32 primitives | `test-tui-protocol`, `test-tui-pipe-name`, `test-tui-win32-pipe` |
| Client on a pseudoconsole with a nonexistent endpoint | `test-tui-pty` when the client is built. Windows hosts without ConPTY skip this case. |

Use an isolated Windows profile and temporary router data for interactive
review. Keep private data out of screenshots and reports. New documentation
images must use current OpenI2Pd branding and must not embed private
identities, paths, tokens or credentials; inherited upstream tutorial media is
documented in [the rebranding audit](REBRANDING.md). See the
[brand guidelines](design/BRAND-GUIDELINES.md) and
[terminal rules](design/BRAND-GUIDELINES.md#terminal-and-tui-rules) for
monochrome/ASCII fallback and screenshot hygiene.

1. Review MSVC and MSYS2/Clang64 builds. Check the installed client and
   its options. Record skipped tests separately.
2. With the local listener enabled, inspect the pipe DACL. Check both a
   foreground router and a service. Confirm an authorized account can
   connect and that an unrelated standard user and a remote client cannot.
3. Use Windows Terminal and VT-capable Console Host. Exercise the default,
   Vi and Emacs profiles, all views, F1, the command catalog in Help,
   preferences and live settings. Cancel a change during review.
4. Inspect English, Spanish, Russian and Simplified Chinese text, wide
   and combined characters, keyboard layouts, selection, monochrome and
   high contrast. Resize during editing and through the minimum size.
   In Help and transfer details, try End, Down and Page Down below
   40 by 6. Restore the window and inspect the final page.
5. Compare native and VT input where available. Check mouse toggling,
   paste handling with harmless sample text, privacy and recovery.
6. Observe log streaming, an occupied pipe and reconnection after a
   service restart. Exit with F10. Check that the router stays up and
   that cursor, screen and console modes recover after exit and errors.

An SDK pipe round trip cannot establish access across accounts. A
ConPTY session alone cannot establish readability in each console host.

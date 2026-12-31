<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# ReactOS experimental compatibility

**Source review only. ReactOS is not a validated platform.** No ReactOS
artifact, release package or execution workflow exists. Enabling
`-DI2PD_EXPERIMENTAL_REACTOS=ON` only defines an explicit Win32 compatibility
build gate; it does not claim that the router, installer or optional clients
run on ReactOS.

## Architecture

ReactOS is treated as a Win32 PE compatibility target that reuses the Windows
backend rather than a fork:

- `applications/PlatformCapabilities.cpp` identifies the platform through its
  registry marker and probes optional exports with `GetProcAddress`/system
  library loading. Version numbers alone never make an API available.
- `applications/PrivateStorage.cpp` requires a fixed local drive, a real
  protected owner-restricted DACL, persistent ACLs, pinned non-reparse
  ancestors and handle-based atomic publication. A filesystem without
  persistent ACLs fails closed.
- The worker isolation model remains owned by `privsep/WindowsIsolation.cpp`
  and `privsep/WindowsIpc.cpp`. AppContainer/LPAC, restricted tokens, Job
  Objects and process mitigations absent from the host cause role refusal;
  there is no weaker fallback.
- Native optional clients reuse the same terminal, named-pipe and private
  storage contracts as Windows; OTR/OpenPGP remain blocked unless their
  provider, credential and isolation requirements are actually available.

## API and security assessment

| Area | Expected ReactOS position | Failure policy |
|---|---|---|
| Win32 PE loader, Win32 APIs, Winsock 2 core | Partial compatibility; verify every export with probes | Missing export refuses the feature |
| Console/VT (`WriteConsoleW`, modes, resize) | Partial; no VT/ConPTY guarantee | Keep headless router/CLI only; do not add PDCurses silently |
| Named Pipes | Core APIs may exist; peer-token/SID and first-instance semantics need verification | Refuse TUI/worker authentication if peer identity checks fail |
| Restricted tokens, Job Objects | Partial/unverified | Worker spawn refuses rather than running unrestricted |
| AppContainer/LPAC | Not assumed | Storage/network/log worker roles refuse |
| NTFS ACL/reparse/persistent ACL | Depends on filesystem and implementation | Private roots, keys and credentials fail closed |
| DPAPI / Credential Manager / CNG | Not assumed | Credential adapters report unavailable; no plaintext fallback |
| OpenSSL 3/Boost/C++23 toolchain | No verified sysroot or packaged toolchain | CMake platform/toolchain configuration remains experimental |
| Desktop COM/tray/SCM | Not assumed | No service registration or installer claim |

## Experimental use

The requested source gate is documented in
[Experimental ReactOS](../experimental/reactos.md). Do not add ReactOS to
release artifacts, the supported-platform table or dynamic CI matrices until
a specifically authorized toolchain, capability review, negative security
tests and runtime report exist. Do not create ReactOS branding, installer
artwork, desktop icon claims or visual mockups that imply a validated
platform; follow the
[experimental identity constraints](../design/BRAND-GUIDELINES.md#experimental-reactos-and-freedos-constraints). FreeDOS is independently documented in
[FreeDOS](freedos.md).

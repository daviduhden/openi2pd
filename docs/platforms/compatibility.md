<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Component compatibility matrix

This matrix uses the required platform-capability vocabulary:

- `NOT_EVALUATED`, `PLANNED`, `PARTIAL`, `IMPLEMENTED`, `STATICALLY_REVIEWED`,
  `EXPERIMENTAL_UNTESTED`, `REMOTE_BACKEND_REQUIRED`, `BLOCKED_BY_PLATFORM`,
  `BLOCKED_BY_SECURITY`, `NOT_APPLICABLE`.

Windows entries describe the checked-in source state conservatively. The
4.3.0 automated Windows jobs passed router, TUI, worker, manual and install
checks on `089cd1795`; `STATICALLY_REVIEWED` for Windows mail/IRC/providers
means the code and contracts are present but manual Windows compilation and
runtime validation remain required, and installer/PE-resource/AppContainer
runtime checks remain manual. ReactOS and FreeDOS are never marked as validated platforms.
The same values are exposed descriptively by
`applications/PlatformCapabilities.*`. The inventory is not an enforcement
gate by itself: runtime callers still rely on direct Win32 failure handling,
provider availability and the existing privilege-separation capability
probes, so a missing mechanism refuses the operation rather than falling
back.

| Component | Windows | ReactOS | FreeDOS |
|---|---|---|---|
| Router | `IMPLEMENTED` | `EXPERIMENTAL_UNTESTED` | `BLOCKED_BY_PLATFORM` |
| CLI | `IMPLEMENTED` | `EXPERIMENTAL_UNTESTED` | `PLANNED` |
| TUI | `IMPLEMENTED` | `EXPERIMENTAL_UNTESTED` | `PLANNED` |
| Default keymap | `IMPLEMENTED` | `EXPERIMENTAL_UNTESTED` | `PLANNED` |
| Vi keymap | `IMPLEMENTED` | `EXPERIMENTAL_UNTESTED` | `PLANNED` |
| Emacs keymap | `IMPLEMENTED` | `EXPERIMENTAL_UNTESTED` | `PLANNED` |
| I2PSnark | `IMPLEMENTED` | `EXPERIMENTAL_UNTESTED` | `BLOCKED_BY_PLATFORM` |
| Mail | `STATICALLY_REVIEWED` | `EXPERIMENTAL_UNTESTED` | `REMOTE_BACKEND_REQUIRED` |
| SMTP | `STATICALLY_REVIEWED` | `EXPERIMENTAL_UNTESTED` | `REMOTE_BACKEND_REQUIRED` |
| POP3 | `STATICALLY_REVIEWED` | `EXPERIMENTAL_UNTESTED` | `REMOTE_BACKEND_REQUIRED` |
| IMAP | `STATICALLY_REVIEWED` | `EXPERIMENTAL_UNTESTED` | `REMOTE_BACKEND_REQUIRED` |
| OpenPGP | `STATICALLY_REVIEWED` | `BLOCKED_BY_SECURITY` | `BLOCKED_BY_SECURITY` |
| IRC | `STATICALLY_REVIEWED` | `EXPERIMENTAL_UNTESTED` | `REMOTE_BACKEND_REQUIRED` |
| IRCv3 | `STATICALLY_REVIEWED` | `EXPERIMENTAL_UNTESTED` | `REMOTE_BACKEND_REQUIRED` |
| OTR | `STATICALLY_REVIEWED` | `BLOCKED_BY_SECURITY` | `BLOCKED_BY_SECURITY` |
| IPC | `IMPLEMENTED` | `PARTIAL` | `REMOTE_BACKEND_REQUIRED` |
| Storage | `IMPLEMENTED` | `PARTIAL` | `BLOCKED_BY_PLATFORM` |
| Credential protection | `STATICALLY_REVIEWED` | `BLOCKED_BY_SECURITY` | `BLOCKED_BY_SECURITY` |
| Privilege separation | `PARTIAL` | `BLOCKED_BY_SECURITY` | `BLOCKED_BY_PLATFORM` |

## Notes

- Windows: the IPC transport is implemented and bounded to eight concurrent
  TUI pipe clients. Windows OpenPGP currently uses an in-process GPGME binding
  in standalone mail; this is not full process-isolation parity with the POSIX
  helper. OTR requires a dynamic same-toolchain libotr/libgcrypt provider.
- ReactOS: Win32 compatibility is an explicit experimental extension of the
  Windows backend. Missing capability probes, persistent ACLs, AppContainer,
  Job Objects or provider runtimes cause refusal rather than fallback.
- FreeDOS: full router/storage/privilege separation are blocked by platform.
  A future lightweight client would require an authenticated encrypted remote
  backend; local OTR/OpenPGP and secrets remain blocked.

See [Windows](windows.md), [ReactOS](reactos.md), [FreeDOS](freedos.md) and
[platform capabilities](../architecture/platform-capabilities.md).

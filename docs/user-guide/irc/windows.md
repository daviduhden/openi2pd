<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# IRC on Windows

The optional native `i2pd-irc.exe` client shares the IRC protocol/session
core, Windows console backend and local router route guard. It does not
require a WSL, Cygwin or MSYS2 shell, ncurses or PDCurses; MSYS2-built
executables still require their runtime and provider DLL closure. **The
native Windows path is statically reviewed; manual Windows CI and
interactive validation are pending and it is not yet part of the release
installer.**

## Build and run

```powershell
cmake -S build -B build-output -G Ninja `
  -DI2PD_BUILD_IRC=ON -DI2PD_WITH_OTR=OFF
cmake --build build-output --target i2pd-irc
```

Use the same account options as the [terminal guide](README.md):

```text
i2pd-irc.exe --socket ENDPOINT --network garden chat.example.i2p 6668 6667 Finch --connect
```

`--socket` is a drive-qualified local endpoint path (UNC and device forms
are refused); the Windows client derives the same protected named pipe as
`i2pd-tui.exe` from it.
Every route is checked before and after connecting to numeric IPv4 loopback;
`--trust-external-tunnel` is the only bypass. The Windows TUI pipe serves up
to eight concurrent bounded clients, so an open TUI and several configured
networks can be admitted without widening the pipe DACL.

## Terminal, keymaps and privacy

The client requires an attached VT-capable console and uses the shared
Default, Vi and Emacs editing profiles. Input is sanitized and decoded as
UTF-8; Windows wide console output handles Unicode. Private messages default
to requiring OTR; channels remain unencrypted on the local IRC tunnel.

## OTR on Windows

Enable `-DI2PD_WITH_OTR=ON` when a dynamic same-toolchain libotr 4.1.1+ and
libgcrypt provider is available (MSYS2 UCRT/Clang packages are one option;
MSVC import libraries must use the same UCRT runtime). CMake discovery does
not currently inspect provider linkage or CRT family, so the packager must
verify the selected provider before distribution. The provider remains
optional and isolated to `i2pd-irc.exe`; the router, TUI and mail processes do
not load libgcrypt/libotr. Without a provider, `--otr-profile` is refused and
protected sends remain unavailable; there is no silent plaintext fallback.

An OTR profile directory must be a drive-qualified local path, owned by the
current user, with a protected DACL limited to that user and SYSTEM; an
existing protected directory may also include built-in Administrators, which
the validator permits only for directories. It needs persistent ACLs, no
reparse points and 16 KiB file ceilings. The client creates its files with
protected owner/SYSTEM ACLs. The Windows backend holds an exclusive
`.openi2pd.lock` handle while the profile is open, creates `identity.key`
without replacement, and atomically replaces `verified` only after comparing
the previous trust list. Profiles remain unencrypted at rest by design; keep
them private and back them up carefully. See the
[Windows OTR guide](otr.md) and [OTR architecture](../../architecture/otr.md).

## Shared-secret authentication

With an OTR-encrypted query open, `/otr smp` opens a masked prompt for the
shared secret on Windows as well. `/otr smp-abort` cancels an active SMP
attempt. Secrets entered at the masked prompt are never placed in chat
text, scrollback or profile files; do not type a literal secret on the
normal command line, where it would be visible before rejection.

## Limitations

- No SASL/password editor, OTRv4 or group encryption is implemented. SMP
  uses the same masked shared-secret prompt as the Unix terminal client.
- Manual Windows validation is still required for console resize/paste,
  Unicode paths, pipe admission, provider DLL/licence staging and OTR
  fingerprint workflows.
- The current Windows release helper stages the router, TUI, native tools,
  runtime DLLs/licenses and compiled CHM, but not `i2pd-irc.exe`; optional
  IRC packaging is pending.

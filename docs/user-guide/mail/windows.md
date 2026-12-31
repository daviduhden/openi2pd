<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Mail on Windows

The optional native `i2pd-mail.exe` client uses the shared Windows console
backend and the local router named-pipe route check. It does not require a
WSL, Cygwin or MSYS2 shell, ncurses, PDCurses or an external mail client;
MSYS2-built executables still require their runtime and provider DLL closure.
**This path is statically reviewed in the source tree; manual Windows CI and
interactive validation are pending. The current Windows release helper does
not stage `i2pd-mail.exe`; bundling it requires a separate reviewed packaging
change.**

## Build

Build `i2pd-mail.exe` with CMake on Windows using the Windows build guide:

```powershell
cmake -S build -B build-output -G Ninja `
  -DI2PD_BUILD_MAIL=ON -DI2PD_BUILD_IRC=OFF
cmake --build build-output --target i2pd-mail
```

Connect the client to a routed local `mail` tunnel (POP3 port 7660, SMTP
7659, or read-only IMAP 7661) as described in the
[mail terminal guide](terminal.md). The Windows client uses the same
`--socket ENDPOINT`, `--imap DESTINATION.i2p`,
`--imap-folder NAME`, `--attachments DIR`, `--drafts DIR`,
`--keymap default|vi|emacs` and `--lang` options. The optional IMAP
folder follows the same validation, quoting/UTF-7/UTF-8, read-only
EXAMINE, mailbox-bound selection and no-write rules as Unix, defaults
to INBOX, requires `--imap` and is rejected with
`--trust-external-tunnel`. Endpoints
and private directories must be drive-qualified local paths; special device
names, UNC paths, alternate data streams and `.`/`..` components are rejected.

## Terminal and private files

`i2pd-mail.exe` is a console application for Windows Terminal, PowerShell
console, Windows Console Host or compatible ConPTY/VT host. It requires an
attached UTF-8-capable console; redirected input fails closed. The shared
Default, Vi and Emacs editing profiles remain available.

Attachments and saved drafts require a dedicated directory owned by the
current user with a protected DACL limited to that user and SYSTEM; an
existing directory may also include built-in Administrators, which the
validator permits only for directories. The directory needs persistent ACLs
(NTFS) and no reparse points or hard links. Files created or replaced by the
client use a protected owner/SYSTEM DACL. Create directories privately and do not share
them with other accounts. Creation, reading and replacement verify the
pinned directory identity and ACL/reparse state through the shared Win32
private-storage backend. The draft file format remains
`openi2pd-draft 1`; restored drafts stay locked until reviewed. The
saved-draft picker lists validated leaf names through that backend.
If an interrupted save leaves `.openi2pd-mail.part`, recovery reports
the path but the shared backend does not yet expose leaf deletion on
Windows; remove that staging file manually after inspecting it. Contacts
and multi-term local search stay in memory like other non-persistent
workspace state.

## Passwords and OpenPGP

Passwords are requested per transaction in fixed memory and are not written
to configuration, history, logs or the shared Credential Manager. Non-ASCII
password input remains refused by the existing mail credential grammar.

If the build enables `I2PD_WITH_OPENPGP=ON` and a maintained GPGME 2.3.1+
installation with a Windows GnuPG 2.2+ engine is discovered, compile with
`--openpgp DIR` support. The Windows binding currently performs offline
GPGME operations inside the mail process, not in the POSIX helper process;
that is a documented isolation difference and is pending a reviewed helper
process and manual validation. Provider calls share a 30-second cancellation
deadline covering setup through reply decoding. Account homes must be private directories
outside attachments/drafts and must not contain `gpg.conf`, `options`,
`common.conf`, `gpg-agent.conf` or `dirmngr.conf`. Headers remain public,
encrypted submissions leave no Sent copy, and protected messages never fall
back to plaintext. See [OpenPGP mail](openpgp.md).

## Limitations

- Listener admission still requires the local router's `APP-ROUTE` generation
  check before and after connect; `--trust-external-tunnel` remains an
  explicit risky choice.
- Windows symbolic-link/reparse and ACL negatives, non-ASCII paths, console
  resize/paste/focus changes, and provider compatibility require the manual
  Windows validation lane.
- The Windows release helper stages the router, TUI, native tools, runtime
  DLLs/licenses and compiled CHM, but not `i2pd-mail.exe`; optional-client
  packaging is a separate pending change.

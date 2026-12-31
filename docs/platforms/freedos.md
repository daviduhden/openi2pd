<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# FreeDOS experimental assessment

**Source review only. FreeDOS is not a supported or validated platform.**
`-DI2PD_EXPERIMENTAL_FREEDOS=ON` fails closed at configure time and
`I2PD_REMOTE_CLIENT_ONLY=ON` has no implemented target yet. No FreeDOS
toolchain file, executable, package or workflow is supplied because the
required runtime and security guarantees are not available.

## Viability summary

| Component | Status | Reason |
|---|---|---|
| Full router (`i2pd`) | `BLOCKED_BY_PLATFORM` | No C++23 runtime with threads/filesystem, Boost.Asio, OpenSSL 3 provider stack, Winsock/POSIX sockets or process memory isolation |
| CLI / TUI / key profiles | `PLANNED` | Only a separate lightweight remote front end is conceivable after a gateway protocol and toolchain decision |
| I2PSnark / storage / privilege separation | `BLOCKED_BY_PLATFORM` | DOS has no ownership/ACL, no preemptive process isolation and no supported TLS/storage stack |
| Mail / SMTP / POP3 / IMAP / IRC / IRCv3 | `REMOTE_BACKEND_REQUIRED` | Could only be thin clients to an authenticated remote backend; no such gateway/client exists |
| OTR / OpenPGP / credential protection | `BLOCKED_BY_SECURITY` | No maintained local crypto/TLS/key-protection runtime; secrets must stay disabled or be handled by a clearly trusted remote backend |
| IPC | `REMOTE_BACKEND_REQUIRED` | Local `AF_UNIX`/named-pipe IPC cannot be exposed directly over a network |

## Technical findings

- 16-bit real-mode DOS and 32-bit DPMI extenders (DJGPP or Open Watcom) do
  not provide the C++23 standard-library threading, filesystem, networking
  and memory-safety baseline required by the core.
- TCP/IP requires third-party packet drivers and libraries such as Watt-32 or
  mTCP, outside the project dependency policy. SAM and I2PControl reject remote
  listeners without authentication and TLS 1.2+; plaintext DOS clients are not
  an acceptable substitute.
- FAT filesystems, 8.3 names, code pages and absence of ACLs do not satisfy the
  private-file and credential rules.
- PDCurses/BIOS text modes can provide an 80x25 presentation, but no DOS
  backend exists and the Windows contract deliberately avoids PDCurses.

See [Experimental FreeDOS](../experimental/freedos.md) and
[FreeDOS remote client](../experimental/freedos-remote-client.md) for the
proposed separated architecture and explicit security boundary. Visual
identity for any future DOS front end is plain ASCII text only (the lowercase
`openi2pd` name and optional
`assets/branding/terminal/compact-ascii.txt`); do not add Unicode, color,
bitmap or mouse-graphics requirements or claim a validated FreeDOS brand
adaptation. See the
[brand guidelines](../design/BRAND-GUIDELINES.md#experimental-reactos-and-freedos-constraints).

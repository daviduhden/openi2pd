<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# FreeDOS remote-client architecture

**Status: REMOTE_BACKEND_REQUIRED, not implemented.** A FreeDOS front end is
only viable as a lightweight client talking to a router or gateway on a
separate modern host. It is not a standalone router and must not expose the
local TUI/application IPC protocol to a network.

## Trust boundary

```text
FreeDOS CLI/TUI (plain text rendering only)
        |
        | outbound authenticated, encrypted transport
        | (existing SAM TLS + token or I2PControl TLS 1.2 + non-default credential)
        v
openi2pd gateway / router on a supported host
        |
        v
I2P network
```

The remote connection must use an existing maintained protocol and TLS
implementation on a modern gateway. The DOS side cannot implement its own
cryptography or borrow a plaintext local socket. If the gateway terminates
TLS and decrypts mail/IRC/OTR/OpenPGP content, that gateway is a plaintext
endpoint; do not describe such a design as end-to-end encryption between the
DOS device and the peer.

## Permitted scope if implemented later

- Read-only router status, basic service status and bounded administrative
  operations already exposed through typed SAM/I2PControl commands.
- Mail/IRC thin views that keep MIME parsing, IMAP/POP3/SMTP state, IRCv3
  negotiation and search on the gateway; the DOS side sends only bounded
  reviewed commands and renders ASCII-safe status.
- 80x25 text, monochrome fallback, incremental redraw, compact forms,
  Default/Vi/Emacs key profiles where key combinations survive the DOS
  console, and explicit ASCII degradation without changing stored UTF-8.
- Plain-text ASCII identity only: the lowercase `openi2pd` name and, where
  space allows, the compact ASCII mark from
  `assets/branding/terminal/compact-ascii.txt`. Do not require Unicode box
  drawing, ANSI/truecolor output, bitmap logos, proportional fonts or mouse
  icons. No FreeDOS visual adaptation is validated; see the
  [brand guidelines](../design/BRAND-GUIDELINES.md#experimental-reactos-and-freedos-constraints).
- All sensitive credential, OTR and OpenPGP operations disabled locally until
  a protected remote channel and explicit trust decision exist.

## Non-goals and blockers

No local IPv4/listener is opened. The TUI protocol (`I2PDTUI/1`) is local-only
by design and is not bridged to TCP. No remote-client executable, gateway
protocol or CMake toolchain target exists in this tree; implementing one
requires a separately approved toolchain, TLS stack and test plan.

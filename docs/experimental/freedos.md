<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Experimental FreeDOS assessment

FreeDOS is blocked as a native router platform. The source tree supplies an
explicit fail-closed configuration gate (`I2PD_EXPERIMENTAL_FREEDOS=ON`) and
documentation, but no toolchain file, build, binary or package. No emulator
or DOSBox validation is performed or claimed.

## Findings

- **Language/runtime:** DJGPP and Open Watcom do not provide the C++23
  standard library/threading/filesystem baseline used by the core. The core
  cannot be lowered to C++17 without abandoning its design rules.
- **Networking:** DOS has no standard socket API. Watt-32/mTCP and packet
  drivers are external dependencies and do not supply the maintained TLS 1.2+
  stack required for remote SAM/I2PControl authentication.
- **Crypto/credentials:** no maintained OpenPGP/OTR provider or secure random
  and key-protection runtime exists under DOS. Local OTR/OpenPGP and credential
  storage remain `BLOCKED_BY_SECURITY`; a remote backend would become the
  cryptographic endpoint.
- **Storage and isolation:** FAT/FAT32 has no ownership, ACL, hard-link or
  no-follow semantics, and DOS is single-tasking without memory protection.
  Private file roots, router storage and privilege separation are impossible
  to guarantee.
- **Presentation:** PDCurses or BIOS text services can provide an 80x25
  terminal in principle, but no DOS terminal backend exists and the project
  deliberately does not add PDCurses to the Windows backend. Any future front
  end uses plain ASCII text with monochrome fallback and no Unicode/color/
  bitmap identity requirement; only the lowercase `openi2pd` name and
  optional `assets/branding/terminal/compact-ascii.txt` are permitted. No
  FreeDOS visual adaptation is validated; see the
  [brand guidelines](../design/BRAND-GUIDELINES.md#experimental-reactos-and-freedos-constraints).

## Toolchain notes

DJGPP (GCC) and Open Watcom were investigated. Neither is configured here;
a toolchain file would be fictitious without a verified compiler, C++ runtime,
TCP/IP library and TLS stack. Any exception for a lightweight client must be
an independent component with its own language standard and an explicit
security review; the core remains C++23.

See [FreeDOS compatibility](../platforms/freedos.md) and
[FreeDOS remote client](freedos-remote-client.md).

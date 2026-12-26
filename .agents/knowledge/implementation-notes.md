<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Implementation review notes

Source invariants to trace through consumers:

- A shared owner extends lifetime. A generation prevents stale completions
  from mutating a replacement. Admission and shutdown need a common gate.
- Look up the IPC type in privsep/Protocol.h. Check version floor, role,
  direction, frame size and descriptor policy on both endpoints. A timeout
  after a write leaves its effect uncertain. Never replay it blindly.
- Use linked provider probes for OpenSSL and LibreSSL. Advertise a capability
  only when its required operations succeed. Preserve failure paths.
- Keep Android SAF URI authority separate from filesystem paths. Check
  revocation, provider failure and stale completion after rebind.

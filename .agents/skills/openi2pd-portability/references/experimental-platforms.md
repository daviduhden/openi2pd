<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->
# Experimental platform reference

Use with `SKILL.md`. ReactOS and FreeDOS are never marked validated from
source inspection.

| Control | ReactOS | FreeDOS |
|---|---|---|
| CMake gate | `I2PD_EXPERIMENTAL_REACTOS=ON` only on Win32 PE | `I2PD_EXPERIMENTAL_FREEDOS=ON` and `I2PD_REMOTE_CLIENT_ONLY=ON` fail closed with concrete reason |
| Toolchain/toolfile | No verified C++23 MinGW/Clang ReactOS sysroot; no invented toolchain file | DJGPP/Open Watcom investigated; no verified C++23 runtime, sockets/TLS, CMake/Ninja chain; no toolchain file |
| Reuse | Windows Win32/TUI/pipe/storage backends + runtime `GetProcAddress` capability probes | None in core; possible separate lightweight remote front end only |
| Security | Persistent ACL, AppContainer/LPAC, Job/restricted-token, DPAPI/Credential Manager absent -> fail closed; OTR/OpenPGP blocked by security/isolation | No ownership/ACL, memory isolation, preemptive processes or maintained crypto/TLS; OTR/OpenPGP/credentials blocked |
| Remote administration | Only outbound authenticated TLS to existing SAM/I2PControl; never bridge local TUI IPC | Same conceptual boundary; no implemented client/gateway/TLS stack |
| Delivery rules | No release artifact, service, workflow or emulator validation | No release artifact, toolchain, workflow or emulator validation |

Matrix vocabulary and current rows live in `docs/platforms/compatibility.md`;
design notes live in `docs/platforms/{reactos,freedos}.md` and
`docs/experimental/`. Keep capability probe status separate from runtime
evidence and record unavailable hosts in `BLOCKERS.md`.

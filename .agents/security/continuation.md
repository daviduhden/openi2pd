<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: agent security continuation.
-->

# Security continuation

Resume from the current worktree and `.agents/tracking/CONTINUATION.md`.
The core still owns legacy network + persistent-write + key authority;
optional workers are delegated behind typed IPC and fail closed when their
OS policy is unavailable. Next priorities:

1. Complete remaining platform backend gaps (OpenBSD imsg/network/crypto,
   Linux cgroup/resource limits where delegable, Windows AppContainer/LPAC
   and artifact/network delegation, macOS public sandbox/XPC/Keychain,
   Android isolated-process/Keystore where compatible).
2. Reduce remaining core persistence/network authority without changing
   wire formats or dropping features; preserve typed operations and
   generation fencing. Treat worker-role markers in TUI/Android status as
   configuration/confirmation state, never as liveness or sandbox-install
   proof; add explicit health attestation only with real platform evidence.
3. Run independent static review of every change before integration, then
   record prepared regressions and pending manual validation. Never commit,
   push, tag, release or execute workflows/builds locally.
4. Keep human docs, `.agents/security/`, tracking registers and affected
   SKILL.md files synchronized with every security change; preserve the
   OpenBSD production `SOCK_SEQPACKET` decision, minimal `stdio` worker
   channels (only Network grants `unix`), cgroup non-rollback boundary and
   directory-sync portability policy.
5. SEC-4507 tracks the December 30 independent audit follow-up
   (REG-0465–REG-0480, VALIDATION-4508), with PROTO-4502 parity closure
   REG-0485 / VALIDATION-4510, IMAP folder/OpenPGP packaging
   VALIDATION-4511 and documentation/skills/comment review VALIDATION-4512.
   All static corrections remain `AWAITING_SUPERVISOR_APPROVAL`; no
   runtime/device evidence exists. Preserve the distinction between source
   review and validation.

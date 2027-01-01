<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: Windows security.

Documents Windows platform isolation.

-->

# Windows security and isolation

Windows optional clients and worker IPC use native mechanisms without
requiring WSL, Cygwin or POSIX emulation: message-mode local Named Pipes
with protected DACLs and `PIPE_REJECT_REMOTE_CLIENTS`, canonicalized pipe
SID validation, peer PID/session/integrity and token SID checks,
impersonated container-SID/LPAC/capability-set checks, a bounded
`WorkerHello` nonce, restricted/AppContainer tokens, mandatory Job Object
containment and process mitigation attributes (ASLR/DEP/CFG/stack
protection).

Restricted tokens are validated by effective privileges, disabled or
deny-only administrative groups, the user/Builtin Users/Everyone/Restricted
Code restricting SID set, low integrity and
default DACL rather than by `TokenElevation`, so a `LUA_TOKEN` from an
elevated parent remains acceptable. Workers inherit no general handles and
use a minimal system-only UTF-16 environment (`CREATE_UNICODE_ENVIRONMENT`,
explicit `SystemDrive`/`SystemRoot`/`windir`) and the system working
directory; file and log access is through parent-delegated handles.

Worker pipes carry a low-integrity no-write-up mandatory label when serving
low-integrity/AppContainer peers, and canonical SID validation rejects
broad groups and malformed package SIDs. Direct file logging and the fixed
router storage root require protected user/SYSTEM DACLs, and optional
mail/IRC private storage uses the shared DACL/reparse/handle backend.
Credential adapters use DPAPI/Credential Manager when available.

## Limits and validation

Creating low-integrity pipe SACLs and the exact restricted-token/`LUA_TOKEN`
layout under service accounts still requires manual Windows validation;
source checks do not establish kernel acceptance. The core still retains
combined network and persistent-write authority. Network, artifact and
torrent worker backends remain pending, and policy-only roles fail closed
before creating a profile, pipe or process.

The optional mail/IRC clients remain standalone and do not link router
archives. Windows OpenPGP currently runs inside `i2pd-mail.exe` without a
separate helper process and requires manual Windows validation; OTR
requires a dynamic same-UCRT libotr/libgcrypt provider. AppContainer/LPAC
runtime probing, role-specific network/artifact workers, cross-user service
checks and installer/service registration remain pending manual Windows
validation. See [Windows worker IPC](../windows-worker-ipc.md) and
[platform capabilities](../../architecture/platform-capabilities.md).

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: agent IPC contracts.
-->

# IPC and operation contracts

Canonical human reference:
[`docs/security/ipc-protocol.md`](../../docs/security/ipc-protocol.md),
[`docs/tui-ipc.md`](../../docs/tui-ipc.md) and
[`docs/security/windows-worker-ipc.md`](../../docs/security/windows-worker-ipc.md).

## Non-negotiable checks

- Transport: anonymous `SOCK_SEQPACKET` socketpair on Unix (OpenBSD imsg
  adapter may carry the same versioned frames where supported); bounded
  message-mode loopback named pipe on Windows; Binder/AIDL only for
  Android's declared service boundary.
- Header: magic, supported protocol version, known type, request id,
  exact payload length and declared per-type ceiling from the shared
  `MessageSpec` registry. Reject unknown types, downgraded types, trailing
  bytes, truncation, malformed fields and oversized frames.
- Authorization: `AllowsOperation(role, type)` and `DescriptorPolicyFor`
  are the only role/descriptor authorities. The request/reply direction,
  pure-worker restriction, broker dual-use exception and typed `Error`
  exception stay in the registry and compile-time checks.
- Identity: Unix peer UID/GID expectations must match the direct child or
  delegating owner; the 25-byte child identity record binds role, nonce,
  uid and gid; Windows reads one bounded `WorkerHello` frame before
  `ImpersonateNamedPipeClient` and binds role/nonce to the spawned
  PID/session, low integrity and token/AppContainer/LPAC/capability
  identity; `OpenThreadToken` uses `OpenAsSelf=TRUE` for the
  identification-level token and `AcceptBound` rejects before any dispatch or
  reply. `AcceptBound` requires an expected container for container
  roles and rejects it for restricted-token roles; `AcceptBoundTestPeer`
  is an explicit test-only same-process seam. OpenBSD
  `ImsgChannel::AdoptValidated` installs `Endpoint` enforcement and checks
  the outer imsg envelope before answering malformed payloads.
- Descriptors: declared per type, `FD_CLOEXEC`, never inherited by default,
  validated for type/mode/ownership/single link and closed on every
  rejection path. Unix worker layout keeps 0/1/2=/dev/null, 3=channel,
  4=optional delegated root, 5=one-shot identity and closes >=6. Windows
  worker entry pins 0/1/2 to NUL, using a read-only NUL handle for
  stdout/stderr when a low-integrity write-up open is denied, or retaining the
  spawn's inherited 0/1/2 only when all three validate as non-console
  character-device handles; stdio is never a log sink or IPC channel.
- Bounded behavior: per-operation timeouts, frame/text/path/error bounds,
  single-flight request IDs, generation fencing, no replay after ambiguous
  writes, one bounded cancellation/violation budget, backpressure and
  shutdown drain ownership.
- No generic shell/path/handle/config/write operation may be added without
  a typed purpose, role allowlist, test and documentation update.

## Current workers

The core can delegate log, fixed router persistence, hash-named artifacts
and private inputs, torrent payload/state, Linux direct SSU2/NTCP2 relays,
pre-provisioned router signing and signed reseed extraction. Remaining
core persistence/network state is explicitly legacy and tracked as the
next migration step.

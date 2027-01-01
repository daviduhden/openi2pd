<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: security architecture.

Documents the security architecture overview.

-->

# Security architecture overview

OpenI2Pd combines a native router core with optional supervised workers
and platform-native isolation. The current source tree separates opt-in
logging, fixed router storage, hash-named artifact/private-input storage,
torrent payload/state storage, Linux direct SSU2/NTCP2 sockets, router
signing and signed reseed verification behind typed, versioned,
authenticated IPC. The core still holds legacy combined network and
persistent-write authority and most long-term keys; it is not yet the
target fully split architecture.

## Trust boundaries and invariants

Trust boundaries are the external I2P network, untrusted persisted and
wire data, worker IPC, local administration/TUI, application clients and
the host OS account boundary. Every boundary is expected to enforce:

- bounded input, explicit request validation and deadlines;
- explicit authorization and owner/generation-fenced lifecycle;
- least privilege with role-specific descriptors and resource names;
- fail-closed policy installation with no silent fallback to an
  unrestricted process.

The target capability split separates network, storage, crypto,
logging and administration so that no process combines external network
access with persistent write authority. The current core is an
intermediate migration state: optional workers move individual
capabilities, while the core still owns other sockets and filesystem
writes. See [threat model](threat-model.md),
[privilege separation](privilege-separation.md),
[process capabilities](process-capabilities.md),
[IPC protocol](ipc-protocol.md) and [platform guides](platforms/linux.md).

## Security objectives and limits

The project aims to protect long-term router and destination keys,
isolate delegated roles, reject malformed peer or persisted input before
it gains authority, keep administrative operations local and typed, and
avoid telemetry or clearnet fallback paths. It does not promise
anonymity against the host OS, applications, same-account processes,
malicious peers or a compromised router core, and source review alone
does not prove a kernel sandbox or device policy is enforced. Detailed
audit and readiness records are maintained with the repository rather
than in the installed documentation tree.

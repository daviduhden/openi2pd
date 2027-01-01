<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Architecture decisions

Read [How the router works](../architecture.md) for the execution path. These
decisions explain constraints on changes that cross component boundaries.

## ADR-001 — Supervise the log writer

Transport sessions, tunnel cryptography and queued messages have shared
lifetime requirements. Start process isolation with narrowly scoped operations
whose ownership can move without duplicating live protocol state.

With supervised Unix logging enabled, the core sends records to the
supervisor. The supervisor owns the child lifecycle and forwards records to
the log writer. The writer owns the sink. Distinguish the daemon's monitoring
thread from the supervisor process and from the writer itself.

```mermaid
flowchart LR
    C[Router core] -->|Log records| S[Supervisor process]
    S -->|Log records| W[Log worker]
    W --> L[File or syslog]
```

This diagram covers one logging configuration. It does not imply that
every filesystem operation follows this route. See
[process capabilities](../security/process-capabilities.md) for other roles.

Cross-cutting invariants for changes across these boundaries:

- An operation carries both sender/role authorization and a bounded codec;
  a capability probe only reports availability and never grants authority.
- Startup failures unwind in reverse dependency order, and shutdown stops
  control entry points before the services they observe. Storage and logging
  remain usable until their consumers are quiescent.
- A lost or ambiguous write acknowledgment is reported as failure rather than
  retried through another channel. Generation checks reject stale replies.
- Optional applications reuse shared platform adapters and fail closed when a
  required mechanism is absent; provider libraries stay out of the router,
  TUI and JNI targets except where documented above.

## ADR-002 — Encode and authorize each worker operation

`privsep/Protocol.h` defines version 8. The network-byte-order header carries
magic, version, type, request ID and payload length. Fields are encoded
individually so compiler layout and padding cannot change the wire format.
The message size limit is 64 KiB and the text limit is 8 KiB. Individual
operations can impose smaller limits.

The `MessageSpec` registry constrains version, receiver, direction, payload
and descriptor handling. Version 6 introduced Linux direct network workers,
7 added fixed router file reads on Unix and 8 added Sybil report listing
and raised the private input selector limit to 96 bytes. Check the version
of an individual operation before accepting a frame from an older peer.

Peer checks and spawn identity complement message authorization. Unix
channels preserve packet boundaries. Windows uses a separate
[named pipe implementation](../security/windows-worker-ipc.md). A new
operation needs a bounded codec, authorization at both ends, explicit handle
ownership and a platform policy. See the [IPC protocol](../security/ipc-protocol.md).

## ADR-003 — Preserve Android application identity

The application ID is `dev.uhden.i2pd`. The Java namespace is
`dev.uhden.i2pd.router`. Changing the displayed name does not change either.
An APK with a different application ID cannot replace an existing installation
in place. Updates also depend on signing continuity.

Use app-specific storage and explicit document grants for user files.
[Android Java 25](../android-java25.md) describes the build toolchain and
the boundary between Java language support and Android runtime APIs.
[Release signing](../android-release-signing.md) covers distribution.

## ADR-004 — Keep one native build graph

CMake defines targets, install components and CTest registrations. The POSIX
Make front end delegates to CMake and defaults to Ninja. This keeps the core
independent of GNU make extensions and avoids the Unix Makefiles generator
on OpenBSD. See the [development guide](../development/README.md).

## ADR-005 — Separate network and storage authority

`privsep/Capabilities.h` records the intended role restrictions. Target roles
must never combine external network access and general persistent writes.
The current router core retains both kinds of authority. A policy row alone
cannot enforce a sandbox on a running process.

- The Unix spawn protocol passes a 16-byte nonce through a dedicated pipe
  outside the command line. The child consumes its identity before normal
  message processing.
- With `privsep.artifacts`, a data worker handles registered artifacts under
  a validated root. Examples include cached RouterInfo records, peer profiles
  and destination private keys. Fixed router files have a separate
  `privsep.routerstorage` path. Inspect the selected worker before changing
  any filename or allowed operation.
- Keep writes on the selected channel. Generation checks discard stale
  replies after a restart. Replaying a write after losing its acknowledgment
  can apply it twice. Report failure when completion is ambiguous.
- Early configuration, enumeration and metadata access still require
  separate review. Linux direct transport relays and delegated signing do
  not move all sockets or long-term keys out of the core.

See [privilege separation](../security/privilege-separation.md) for the
configuration and the remaining limits of each backend.

## ADR-006 — Preserve existing identifiers

Use OpenI2Pd for the project display name. Preserve upstream copyright and
provenance, the `i2pd` executable, library identifiers and persisted paths. A
later change
to paths or command names needs compatibility handling for existing service
definitions, packages and router data. See [project identity](../REBRANDING.md).

## ADR-007 — Share optional-application platform adapters

Optional mail and IRC clients use shared platform adapters for the terminal,
local route guard, loopback sockets, private storage, console startup and
credential protection instead of duplicating OS checks in protocol code. See
[platform capabilities](platform-capabilities.md). Capability probes fail
closed and never grant authority by themselves. Windows OpenPGP currently
uses an in-process GPGME binding in standalone mail pending a reviewed helper
process; OTR remains optional inside the standalone IRC process. Experimental
ReactOS and FreeDOS states are recorded in the
[component compatibility matrix](../platforms/compatibility.md) and never
imply runtime validation.

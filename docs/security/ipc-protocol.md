<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: ipc protocol.

Documents project documentation.

-->

# Internal IPC protocol

## Transport

- Anonymous `socketpair(AF_UNIX, SOCK_SEQPACKET)` between related processes.
- `SOCK_CLOEXEC` is applied; if the kernel rejects the flag combination, the
  code retries without it and sets `FD_CLOEXEC` explicitly. A failure to set
  `FD_CLOEXEC` is fatal rather than leaking a descriptor across `exec`.
- No TCP, no globally named UNIX socket for internal worker IPC.
- The core starts a supervisor process (`--privsep-worker supervisor <fd>`),
  which owns the log worker and forwards log records. The log worker itself is
  still started as `--privsep-worker log <fd>`. The OpenBSD on-demand
  torrent-storage broker is disabled because it required the forbidden `exec`
  promise; isolated OpenBSD torrent storage uses pre-created reserved workers.
  Broker messages below describe the versioned protocol and its tests unless a
  production path is called out explicitly.
- Each process receives its channel descriptor as argument `3`, not through an
  environment variable. It verifies that the descriptor is an inherited
  `SOCK_SEQPACKET` socket (`fstat`/`S_ISSOCK` and `SO_TYPE`) and rejects any
  other descriptor number, so a manual invocation cannot downgrade the
  transport to a stream/regular file or alias the inherited root at fd 4.
- Peer identity is checked with `getpeereid` (OpenBSD/BSD) or, on Linux, with
  a per-message `SCM_CREDENTIALS` expectation. `SO_PEERCRED` reports the
  credentials captured when the socket was **created**; after a root core drops
  a worker to `privsep.user`, comparing every frame against that record rejects
  the worker's own replies. Production channels therefore carry an explicit
  `PeerExpectation`: the core requires the worker uid/gid and the direct child
  pid, a worker requires its own uid (or uid 0 for the delegating root core),
  and an adopted broker socket requires the worker uid. The caller that created
  the socketpair and forked the child is the only party that knows the
  topology, so it sets the expectation. A record with a mismatched or missing
  credential is rejected. A cross-UID test needs a second identity.
  Keep evidence from that case separate from same-UID coverage.
- Every operation has a timeout and bounded message size.
- A Unix worker checks a one-shot **25-byte identity record** on
  descriptor 5 with layout `[role u8 | nonce 16 | uid u32 BE | gid u32 BE]`.
  The forked child writes it after its credential drop. The worker requires the
  record's role to match `argv`, its uid/gid to match `geteuid()/getegid()`,
  a non-zero uid and exactly one record (a trailing byte or a still-open writer
  is rejected), then closes fd 5 before reading any frame. The nonce is never
  logged or formatted.
- The Windows message-mode pipe has no descriptor channel, so the spawn proof
  is a typed `WorkerHello` frame (version 5): `u8 role | u8 nonce length (32) |
  nonce`. The worker connects with `ConnectBound` to the spawned parent
  PID/session, sends `WorkerHello`, and the server consumes it with
  `AcceptBound` after impersonating the client and checking the user SID,
  PID/session, AppContainer SID (when the role uses one) and the nonce. Only
  then is the channel's role bound and the registry applied.
- The Unix descriptor layout uses 3 for the channel, 4 for an inherited storage root
  (only for `*-inherited` roles), 5 = one-shot identity record, 0/1/2 =
  `/dev/null`, >=6 closed. A role without a root closes fd 4 explicitly; stdio
  is pinned even for a directly invoked worker so a terminal, rc.d log pipe or
  socket-activation descriptor is never writable.
- A channel peer must have the worker's own uid or, for an unprivileged worker,
  uid 0 (the root core that delegates the role). The channel is an anonymous
  `socketpair` with no pathname for another local client to connect
  to. The launch record checks the role and credentials inherited by
  the worker. Channel identity comes from the kernel. Keep descriptors
  private and treat the service account as trusted.

## Frame

```
0                4        6        8                 12              16
+----------------+--------+--------+-----------------+---------------+
| magic "IP2P"   | ver=8  | type   | request-id      | payload-len    |
+----------------+--------+--------+-----------------+---------------+
| payload (0..65536-16 bytes)                                      |
+-------------------------------------------------------------------+
```

All integers are network byte order. The header is encoded field-by-field; no
C++ object memory is transmitted. `Channel::Send` builds the 16-byte header and
passes the caller-owned payload as a second iovec, so the hot path does not
concatenate a second copy of every frame. `Encode()` remains the contiguous
form used by tests and the `imsg` adapter.

Limits:

- Header: 16 bytes.
- Total frame: 64 KiB (65536 bytes); payload at most 65520 bytes.
- Text field: 8 KiB (8192 bytes). Path/error fields have explicit smaller
  bounds (4096 bytes / 256 bytes).
- Log text is truncated at the text bound because it is a diagnostic string.
  Path fields use a fallible encoder: an over-long path or embedded NUL is
  rejected, never silently shortened to a different filesystem object.
  Decoding a declared text length above the bound, or beyond the remaining
  payload, fails with `BadField`.
- A declared frame length that does not exactly match the `SOCK_SEQPACKET`
  record fails with `Malformed`; a declared length above the payload limit
  fails with `TooLarge`. Truncated datagrams (`MSG_TRUNC`) are rejected.
- Log text is additionally sanitized (strict UTF-8 walk; C0/DEL/C1 including
  U+009B neutralised; invalid sequences replaced) by the worker.

## Message registry

`privsep/Protocol.h` owns one `MessageSpec` row per type:
`{type, minVersion, direction, receiving roles, payload ceiling, descriptor
policy}`. Encoders, decoders and `Channel` all read it, and a compile-time
`ValidateMessageRegistry()` check requires a contiguous 1..N table with a
per-type ceiling below the frame maximum and a version inside the supported
range. Adding a type without a deliberate role/limit/descriptor decision does
not compile.

- `Encode` refuses an unknown type and a payload above that type's ceiling.
- `Decode` refuses an unknown type, a type carried in a version older than its
  `minVersion` (no downgrade reinterpretation), and a payload above the
  per-type ceiling.
- `AllowsOperation(role, type)` is derived from the same table: a worker role
  can only receive request-direction types and the requesting side can only
  receive reply types, with the registry-pinned exceptions for `Error` (any
  receiver), `WorkerHello` (core pre-dispatch) and the broker's dual-use
  `TorrentStorageSupervisorReply`. The hand-written allowlist no longer exists.
- `DescriptorPolicyFor` is the only authority for whether a frame may carry a
  descriptor and of which kind.

## Message types

| Type | Direction | Payload |
|---|---|---|
| `ConfigureLog` | core → supervisor → log worker | path mode: `u8 syslog`, `u32 path-len + path`, `u32 tag-len + tag` |
| `ConfigureRotatingLog` | core → supervisor → log worker (v6, 44) | Same fields as ConfigureLog. File only. No descriptor. |
| `LogDelivery` | log worker → supervisor → core (v6, 45) | Matching record ID. One byte for dropped (0), primary (1) or secondary (2). |
| `RouterStorageReadRequest` | core → router storage (v7, 46) | 9 bytes: generation (u32), fixed file ID (u8, 1..4), limit (u32; zero queries length only, otherwise 1..32768). No descriptor. |
| `RouterStorageReadReply` | router storage → core (v7, 47) | 14 bytes plus data: status (u8: 0 ok, 1 missing, 2 rejected), file ID, echoed generation, complete length (u32) and data length (u32), followed by exactly that many bytes up to 32768. Non-ok replies carry no length or data. No descriptor. |
| `DataStorageListRequest` | core → data worker (v8, 48) | 5 bytes: generation (u32) and artifact kind (u8, only 16 = SybilReport). No descriptor. |
| `DataStorageListReply` | data worker → core (v8, 49) | 10 bytes fixed plus `count` u64 epochs: status (u8), kind (u8), generation (u32), count (u16, 0..1024), truncated (u8), reserved zero (u8). Epochs are newest-first strictly descending; ceiling 10 + 8*1024 bytes. Non-ok replies carry no epochs and truncated=0. No descriptor. |
| `ConfigureLogFd` | direct test/legacy path only | same payload, plus exactly one `SCM_RIGHTS` file descriptor for a file sink |
| `LogRecord` | core → supervisor → log worker | `u8 level`, `u64 timestamp`, `u32 text-len + text` |
| `Shutdown` | parent → worker | Empty. The worker exits without a reply. |
| `Ping` | core → worker (request; v1) | empty; request-id echoed. Used as the bounded configure/readiness handshake; the core never accepts `Ping`. |
| `Pong` | worker → core (reply; v1) | empty; request-id echoed; received only by the core. |
| `Error` | any endpoint → any endpoint (reply; v2) | `u16 offending-type`, `u8 ErrorCode`, bounded detail string; no descriptor. Receivable by every endpoint so a refused worker can read the refusal, and the core can send it for a refusal. |
| `ConfigureTorrentStorage`, `SpawnTorrentStorage`, `ConfigureRouterStorage` | typed storage setup | see `docs/torrent/storage-worker.md`; no generic path/write operation |
| `TorrentStorageRequest` / `Reply`, `RouterStorageRequest` / `Reply` | typed storage operations | bounded handle/path request and status reply |
| `ConfigureDataStorage`, `DataStorageRequest`, `DataStorageReply` | core → data worker | canonical artifact name + bounded bytes; see `docs/security/process-capabilities.md` |
| `ConfigureTorrentStorageSupervised` | core → torrent-storage supervisor | typed supervised-storage setup; see `docs/torrent/storage-worker.md` |
| `WorkerHello` | worker → supervisor/server (v5) | `u8 role`, `u8 nonce-len`, nonce (32 bytes on Windows); spawn proof |
| `ConfigureRouterSigner` | core → router signer (v6) | Generation (u32), identity hash (32 bytes), one read-only regular file descriptor |
| `SignRouterInfo` | core → router signer (v6) | Generation (u32) and unsigned descriptor including identity, up to 4032 bytes |
| `ConfigureRouterSignerSSU2` | core → router signer (v6, 38) | Same identity, generation and descriptor as ConfigureRouterSigner, with SSU2 authorization. |
| `SignSSU2` | core → router signer (v6, 39) | Generation, purpose, one or two hashes and fixed control fields, up to 101 bytes. |
| `RouterSignature` | router signer → core (v6) | Generation (u32), followed by 64 signature bytes only for a signing request |
| `ConfigureNetwork` | core → network (v6) | Up to two UDP bindings, 47 bytes |
| `NetworkExchange` | core → network (v6) | Up to eight datagrams, 12177 bytes |
| `WindowsRouterWrite` | core → Windows storage (v6) | 31 bytes. File ID (u8), length (u16), staging handle (u64), volume (u32), file index (u64), read-only mapping handle (u64), all big-endian. Reply uses `RouterStorageReply`. |
| `WindowsRouterRead` | core → Windows storage (v6) | Type 37. Same 31-byte layout, existing file handle and writable output mapping. A zero mapping requests size confirmation only. Zeroes after a valid file ID request acknowledgement of an absent leaf. Reply uses `RouterStorageReply`. |
| `ConfigureWindowsLog` | core → Windows log (v6) | Child-local handle (u64), volume (u32), file index (u64), all big-endian. Request 1 once, then Ping/Pong 2. When the log byte budget is reached, the worker answers the barrier Ping with a typed `Error` (offending `LogRecord`, `Busy`) so the supervisor counts a dropped record without terminating the worker. |
| `NetworkReply` | network → core (v6) | Sent mask and up to eight datagrams, 12178 bytes |
| `ConfigureStream` | core → network (v6) | Zero to two TCP bindings, 47 bytes |
| `StreamExchange` | core → network (v6) | Poll or one numeric connect, 35 bytes |
| `StreamReply` | network → core (v6) | Empty result or failed attempt, 16 bytes |
| `StreamSession` | network → core (v6) | Session and numeric peer, 43 bytes and one anonymous local stream socket |
| `Cancel` | core → storage worker (v4) | `u32 request-id`; advisory, no reply, never a rollback |

Per-type payload ceilings come from the single `MessageSpec` registry
(`privsep/Protocol.h`), not from ad-hoc checks: the 64 KiB frame limit is an
upper bound, while frames such as `ConfigureLog`, `LogRecord`, data-storage and
router/torrent storage requests have smaller declared ceilings. A frame above
its type ceiling is `TooLarge` even when it fits the 64 KiB transport bound.
Descriptor policy per type: `None` for every control/log/storage-request frame, including the v7 fixed-router-file read family and v8 data-storage list family;
`RequiredFile` for `ConfigureLogFd` and both RouterSigner setup messages, `OptionalDirectory` for the three configure
frames that may carry a delegated root; `OptionalSocket` for
`TorrentStorageSupervisorReply` (the broker acknowledges without a descriptor,
the supervisor hands one accepted worker socket to the core, which still
requires it before adoption). A received descriptor is `FD_CLOEXEC` and is
closed on every rejection path.

In the supervised Unix path the core sends `ConfigureLog` or
`ConfigureRotatingLog` without a descriptor. The supervisor configures
the worker through a separate channel. The worker opens the primary
and any `.next` file with `O_CLOEXEC`, `O_NOFOLLOW`, `O_WRONLY` and
`O_APPEND`, using mode 0600 for creation. The supervisor rejects
unexpected descriptors. Linux still gives that supervisor the
filesystem rights of its account. The separate `ConfigureLogFd`
operation lets a direct sender transfer one pre-opened file with
`SCM_RIGHTS`. The sender validates the path and tag before creating
the file and closes its copy after sending. Replacement channels
retain the original direct, proxy or rotating proxy mode.
Rotation requires a file path with room for the five-byte `.next`
suffix inside `MAX_PATH_SIZE`. The supervisor checks this before
launching a worker.

A POSIX log worker rejects `LogRecord` before configuration, unknown types
and malformed or oversized fields. It accepts `Ping` and `Shutdown` before
configuration. The supervisor and log worker each allow five seconds to
receive the first configuration. An early ping or refusal cannot renew
that deadline. After setup both endpoints charge duplicate configurations
to the shared violation budget and return a correlated `BadField` while
retaining the original destination. The supervisor accepts only the two
descriptor-free configuration types. Embedded NUL in `path` or `tag`
is rejected so the worker cannot open a different path than the parent
encoded. A pre-opened log
descriptor must be write-only and already in append mode. The worker
checks the configured path, device, inode, owner and single link before
changing permissions or attaching a stream. File logging retains the
verified descriptors through confinement and [rotation](../administration/README.md#rotate-a-unix-log).

Each Unix `LogSink` uses one five-second monotonic deadline for sending
the configuration, sending `Ping` and receiving the matching `Pong`.
This bounds IPC waits. A blocking filesystem call can still overrun the
deadline. A sink accepts records only after readiness. A failed initial
exchange closes that channel. A failed reattachment discards the candidate
and preserves the previous channel. No local file fallback is enabled.

The sender redacts known sensitive fields and sanitizes the bounded text
before framing a `LogRecord`. The receiver repeats these checks before
output. Both the supervisor and worker reject levels outside 0 through 5.
With rotation, the sender accepts a `LogDelivery` only for the current
record ID and within the one-second send and reply deadline.

Storage requests are fixed-name or bounded relative-path operations under
a delegated root. File and socket authority is operation-specific.

## Signed reseed verifier

With `privsep.reseedverifier=true` one unprivileged process is provisioned
after daemonization and before netDb startup. On OpenBSD it starts before
the process creation barrier, then pledges only `stdio`. The core retains
`proc` to reap this child. On Linux the verifier uses the crypto role's
socket-denying seccomp profile and Landlock with no delegated path.
Windows uses the [capability-free verifier LPAC](windows-worker-ipc.md)
and an authenticated message-mode pipe.
No directory, file descriptor, private key, mirror URL or destination
identifier is an input to the protocol.

The core owns transport, signer selection, certificate and CRL checks.
It authenticates the original SU3 bytes before transfer. The worker
rechecks the signature with that exact public key and extracts into
memory. SU3 signature checking covers DSA-SHA1 (when the crypto provider
permits the SHA-1/DSA operation), RSA, ECDSA and Ed25519/RedDSA; an
unsupported provider path or signature type fails closed. The core admits
a complete response only, then applies its own
per-record expiry, signature, identity and network checks. The core still
parses the SU3 envelope. A compromised worker could omit or substitute
independently valid records. Isolation does not prove archive membership
against a malicious worker.

| v6 operation | Bound and correlation |
|---|---|
| 30 `ReseedBegin` | Strictly increasing batch generation, total length, freshness bit, signer ID and one DER public key, up to 2,048 bytes |
| 31 `ReseedChunk` | Generation, contiguous byte offset and up to 8,192 bytes |
| 32 `ReseedExtract` | Generation after exact input completion, returns candidate count or a parser refusal |
| 33 `ReseedNext` | Generation and next index, up to 400 records, followed by one mandatory close at index=count |
| 34 `ReseedReply` | Same request ID, generation and operation, with index and up to 4,096 bytes for one record |

The worker accepts at most 8 MiB of signed data plus a 512-byte signature.
The client has one 20-second budget across messages. Wrong correlation,
quota violations, cancellation in flight, channel loss or timeout retire
the worker without local extraction or automatic replay. Restart the
daemon to restore a lost worker. A fully correlated parse refusal permits
a new generation. Unsigned ZIP import is disabled with this option.
Every result, including zero candidates or parser refusal (count
`UINT32_MAX`), needs an explicit close. The terminal reply contains
only the count after the correlation fields. No candidate reaches the
core admission path until this acknowledgement is complete. An older
worker that omits it cannot be used with this client. Deploy the worker
and core from the same executable. The TUI shows aggregate counts.

The worker handshake, negative Linux profile checks, re-verification of
a generated multi-frame fixture, and interrupted uploads require manual
CI. OpenBSD denial under pledge and live Java inputs remain unverified.

## Fixed router-file reads

Protocol v7 adds the Unix fixed-router-file read family used by the
installed router persistence reader. There are four fixed IDs, in the
same order as the write protocol: 1 = `router.keys`, 2 = `router.info`,
3 = `ntcp2.keys` and 4 = `ssu2.keys`. A request carries no path field.
`limit=0` queries the complete length without transferring bytes; a
nonzero limit requests 1..32768 bytes and fails with `Rejected` when the
file is larger. The reply echoes the file ID and generation so the core
can reject a stale or substituted worker answer; every reply has a
14-byte header and no descriptor.

The router-storage worker opens the named leaf with `O_NOFOLLOW`, then
checks both before and after the exact read that it is a nonempty regular
file owned by the worker with one link and at most 32768 bytes. It also
rechecks device/inode and size after reading. `Missing` means the leaf
does not exist and returns length zero. `Rejected` covers unsafe, empty,
oversized or concurrently replaced files; transport loss, malformed or
error replies and a stale generation also return failure and retire the
channel. The client never replays a read and scrubs its output buffer on
every failure or absence result. An empty output buffer is a length-only
query and returns the complete size, zero for absence, or failure.

Daemon startup installs the reader on Unix and Windows whenever router
storage is configured or a router signer is active. A configured
isolation mode without the reader fails startup instead of falling back
to direct reads. A router signer also requires an enabled router-storage
worker and installed reader. A version-6 worker rejects the v7 header and
read types with `UnsupportedVersion`; upgrade the daemon and workers
together.

## RouterInfo signer

Linux `privsep.routersigner=true` requires an existing service-owned
`router.keys` of exactly 455 bytes (Ed25519 and X25519), with one link
and no group or other permissions. It also requires
`privsep.routerstorage=true` and the installed v7 router-storage read
capability; delegated signing never falls back to direct router-file
reads. Use the default network with no router family. Incompatible
configurations fail startup. There is no generated replacement key,
automatic downgrade or signing fallback. The operating system must
support Landlock and seccomp. Use a trusted, exclusively managed data
directory. This initial mode is unavailable on Android and other systems.

Use foreground supervision. A subsequent daemonization fork would
separate the child worker from its original process owner.
The core preopens a no-follow read-only descriptor, reads only the
identity and X25519 prefix and validates the public pair. Role 11
(`router-signer`) loads the provider before confinement. It disables
dumping, denies socket creation, filesystem reads by path, execution
and persistent writes. It checks the same descriptor and identity
hash, reads the signing seed by offset and validates the pair. Both
sides release the descriptor at setup. Both have temporary authority
over the combined file. The core retains data-directory access and
the encryption key. This separation limits resident signing material,
while access to the on-disk seed still needs independent enforcement.

One generation owns one worker. A five-second startup exchange is
followed by single-flight signing with a one-second IPC deadline and
strictly increasing request IDs. The worker admits at most 64 requests
per minute, parses the unsigned descriptor, checks the exact identity,
network and a two-minute timestamp window, then verifies its output.
The core independently verifies the signature over the original bytes
before publication. Failure preserves the last signed buffer. A bad
request or a lost reply ends signing for this run. The TUI reports
the last observed result and rejection count. This is not a continuous
liveness check. When SSU2 is enabled, provisioning separately admits relay requests,
Bob rejections, Charlie rejections and acceptances, and Alice and
Charlie peer tests. The worker reconstructs the prologue, checks
identity and time (120 seconds either way) and only admits control
signing below 32 used requests in the shared minute budget. A
generation-only RouterSignature is a recoverable control refusal.
The core owns session and endpoint validation, a queue of up to
16 outstanding requests and a two-second result lifetime.

## Direct UDP worker

The Linux-only `privsep.network` mode delegates direct SSU2 to the
`network` role (spawn identity 10). The worker accepts a single configuration
on its authenticated channel, opens UDP sockets, then installs a syscall
allowlist before acknowledging. The network profile requires Landlock
with no delegated filesystem paths. The sealed worker cannot open files
or create new sockets. No descriptor, key or session object crosses the
channel. SOCKS configuration and unsupported platforms fail startup.

Each payload starts with a nonzero big-endian generation (u64) and a count
(u8). Configuration uses request 1, with one or two distinct families.
Each address is a family byte (4 or 6), a nonzero big-endian port (u16)
and 16 address bytes, right-padded with zeroes for IPv4. Exchange and
reply entries add a big-endian u16 length and 32–1500 bytes. A reply
adds a successful-send bit mask after the count, with bit zero for
the first outbound packet. Configuration gets an empty reply.

One I/O thread owns the single outstanding exchange. Request IDs advance
strictly without wrap. The pre-send queue caps at 256 datagrams plus
one in-flight batch. The configuration deadline is five seconds and
each exchange shares a one-second send/receive deadline. A lost reply
retires the channel and triggers ordered shutdown without replay or
fallback. The worker polls up to ten milliseconds on empty submissions.
The status field `network.udp` is 0 for native operation, 1 for an active
delegation and 2 for an unavailable requested worker. Local queue
admission is distinct from a successful kernel write. NTCP2 delegation
is independent. Auxiliary connections remain in the core.

## Direct TCP worker

On Linux, `privsep.ntcp2` starts a separate instance of the network role.
Its first request selects the TCP loop for its lifetime. Setup uses the
UDP configuration encoding with zero, one or two listener addresses.
Zero means outbound only. The daemon requires direct NTCP2, wildcard
bindings, no proxy and no mesh transport. A failed bind, sandbox or
configuration aborts startup. Listener sockets stay in the worker.
After setup seccomp restricts socket creation to nonblocking TCP sockets
and anonymous local stream pairs with close-on-exec. New binds, listeners,
file opens and process creation are denied. This delegates transport I/O
without removing the core's own OS networking privileges.

After configuration, requests and replies start with big-endian generation
and attempt numbers (u64 each). The generation is nonzero and constant
per channel. Each nonzero request attempt strictly increases and includes
one peer in the UDP address encoding. Zero polls for completions. A
descriptor-free reply with attempt zero acknowledges configuration or
reports no event. A nonzero attempt in this reply reports connect failure.
A session reply adds an increasing nonzero u64 session number, one peer
and exactly one SCM_RIGHTS socket. Attempt zero denotes an incoming
connection. An outbound completion must match a pending attempt and
exact peer. One poll can return an earlier attempt's completion. Request
IDs advance from 1 without wrap and every reply echoes its request ID.

The core checks both anonymous socket names, stream type, flags and
SO_PEERCRED against the spawned worker. Closing the local socket retires
the relay. NTCP2 retains the handshake, cryptography, peer policy, timers
and admission checks. No TCP descriptor, key, host name or plaintext
protocol payload is sent over control IPC. The worker sees transport
bytes and numeric endpoints. Endpoint policy and authentication remain
core responsibilities. The worker is trusted to report source addresses.

The worker caps connecting plus active streams at 1024, with up to 64
pending connects and 4096 bytes buffered in each direction per stream.
A buffered chunk must drain within thirty seconds.
The core limits active attempts to 64 and queues at most 128 events.
Connections keep the ten-second NTCP2 establishment deadline. Control
I/O uses one thread, five seconds at setup and one second per exchange.
Channel loss or timeout revokes the generation and requests shutdown.
There is no direct TCP fallback, replay or in-place worker replacement.
The TUI reports `network.tcp` as 0 for direct mode, 1 for an active worker
and 2 for an unavailable requested worker.

## Enforcement and recoverability

`Channel` has two explicit policies:

- `Transport` (default, used by request-issuing clients and the raw transport
  tests): framing, size, credentials and the single-descriptor rule only.
- `Endpoint` (every serving worker and the supervisor/broker): additionally
  enforces the per-type descriptor policy and answers an *attributable* frame
  fault with a typed `Error` correlated by request id, closing any descriptor,
  instead of dropping the connection. A record is only attributable when its
  magic, version and declared length are consistent, so a corrupt header can
  never choose a request id. One channel-owned budget
  (`MAX_PROTOCOL_VIOLATIONS = 8`) is shared by framing/descriptor refusals and
  worker semantic refusals; exceeding it is terminal. Credential and
  ancillary-data failures stay fatal in both modes.

Timeouts are absolute deadlines in both directions. A receive timeout returns
an empty result and leaves the channel open on every backend; only a broken
pipe, an oversize record, a corrupt/credential fault or an exhausted violation
budget closes it. Linux, OpenBSD and experimental FreeBSD `Channel` and the Windows message-mode pipe
implement the same contract (the Windows path previously closed the pipe on
`ERROR_TIMEOUT`, which terminated any polling worker after one idle period).

Backpressure is credit- and deadline-based rather than an unbounded queue: one
reader per endpoint, single-flight storage requests, a bounded fault budget and
the kernel's `SOCK_SEQPACKET` buffer are the only buffering. A `Send` that
cannot queue the record before its absolute deadline fails (`send timeout`) and
the caller must not replay a mutation; there is no user-space backlog that a
peer can grow without bound.

`Cancel` is advisory because the storage workers are single-flight and
synchronous: a cancel observed after the mutation started cannot roll it back.
The client never replays such a request, drains the outstanding reply to keep
the channel in sync and reports the operation as failed (`Busy`). The worker
suppresses a matching request that has not run yet. `Busy` also covers
request-id exhaustion and a busy single-flight slot; neither poisons the
channel.

## Authorization

- Every server dispatch checks `AllowsOperation(EndpointRole, MessageType)`
  before its switch. The answer comes from the message registry; a type valid
  for one endpoint (for example `LogRecord`) is a bounded typed
  `NotAuthorized` refusal on every other endpoint, never an accepted frame.
- A wrong-direction frame cannot be injected: worker roles are only listed as
  receivers of request-direction types and the requesting side only of reply
  types. The only reply types a non-core endpoint may receive are `Error` (any
  receiver, so a refused worker can read the refusal) and
  `TorrentStorageSupervisorReply` (the storage broker's dual-use
  acknowledgement); `Pong` is received only by the core.
- Log worker only accepts log/configure/shutdown/ping operations. Router,
  torrent and data storage accept their own setup/request/shutdown/ping types
  plus the advisory `Cancel`. The broker protocol only accepts
  configure/spawn/shutdown/ping.
- `Shutdown` and `Ping` payloads must be empty. A descriptor on `Ping`,
  `Shutdown` or a log record is rejected. A capped Windows log record is a
  counted drop, not a fatal worker or supervisor failure.
- Router storage reads or writes four fixed filenames; torrent storage accepts
  only bounded paths beneath its delegated root. The v7 read family is limited
  to bounded byte reads of those fixed leaves and returns length, absence or a
  typed rejection. No generic `write_file(path,data)` API, arbitrary secret-read
  operation or command execution operation exists.
- Storage requests must use strictly increasing request IDs. A duplicate,
  replayed or out-of-order request is rejected without re-executing a mutation.
  The broker protocol similarly drops stale spawn IDs and reports per-request
  path/capacity failures as typed `Error` replies without killing live workers;
  the OpenBSD on-demand broker itself is disabled in this tree.
- Descriptor passing is operation-specific and registry-declared. An endpoint
  in `Endpoint` enforcement mode closes and answers with `BadField` any
  descriptor on a type whose policy is `None`, any descriptor of the wrong
  kind, and any missing descriptor a `Required*` policy demands. `ConfigureLogFd`
  accepts exactly one regular file and binds it to the configured path by
  identity; torrent storage accepts one validated root descriptor (or inherits
  it at fd 4 on OpenBSD). Adopted worker channels are
  re-validated as `AF_UNIX/SOCK_SEQPACKET` (where `SO_DOMAIN` exists), not
  listening, with the expected peer UID and `FD_CLOEXEC`; Linux enables
  `SO_PASSCRED` before use. There is no generic descriptor-passing API.
- `WindowsServer::AcceptBound()` binds the accepted pipe to the spawned
  worker PID/session, requires an expected container for every
  AppContainer role, rejects a container for restricted-token roles and
  requires the peer's low mandatory integrity level; SID equality alone
  remains only for legacy/tests. `AcceptBoundTestPeer()` is an explicit
  same-process test seam that preserves user/PID/session/nonce checks but
  skips the container/low-integrity spawn requirements and must never be
  used in production. The Windows log path duplicates the append handle
  only after authentication.

## Failure behavior

- `send`/`recv` failure closes the channel. A peer close is reported as an
  error, distinct from a receive timeout, so the worker exits instead of
  polling a closed socket forever.
- The router drops log records if the worker channel closes; it never falls
  back to opening the log file in the core process.
- A serving endpoint answers an attributable frame/descriptor fault or a
  semantic refusal with a typed `Error` and continues; after
  `MAX_PROTOCOL_VIOLATIONS` (8) total channel-owned tolerated faults across
  both categories, or on any credential/ancillary failure, the worker exits
  with failure.
- On Linux the log supervisor starts one worker and can replace it.
  The backoff starts at 250 ms and doubles up to 30 s. The limit is
  eight consecutive attempts with a reset after 60 s of stable operation.
- On OpenBSD the supervisor configures one active and one reserve
  worker before pledging. Only the active one receives log records.
  Promotion uses the reserve channel. The supervisor has no further
  reserve and cannot execute another image. The sandboxed core cannot
  replace the supervisor.
- When the supervisor restart limit is reached, it exits. The core keeps a
  bounded 8192-record logger queue and drops records after that; it never opens
  the log file. Opt-in router and torrent storage workers exist, but the core
  still combines network and most persistent writes; global separation is not
  claimed.
- Liveness detection uses process status, the initial readiness exchange
  and channel failures. A blocked worker can go undetected while its
  channel accepts records. There is no steady-state watchdog. A send
  timeout or failed rotation acknowledgment detaches the channel and
  counts the record as dropped. The owning monitor can then stop the
  process and apply the platform's replacement policy.
- A zero-length `SOCK_SEQPACKET` record is consumed and is not treated as
  peer EOF, but it must satisfy the same Linux `SCM_CREDENTIALS` expectation as
  a data frame. A socket handed over by a broker is rejected at adoption if a
  record is already queued, so the broker cannot pre-load a frame whose kernel
  credentials would impersonate the worker. More than eight consecutive empty records in one receive call
  is a flood error. Only a hangup/error poll event is terminal.
- The storage-broker protocol returns `Error{Busy}`/`Error{NotAuthorized}`/`Error{
  Internal}` for capacity, path-replacement and worker-spawn failures. These
  do not destroy already-granted storage channels. Malformed frames,
  unauthenticated peers and descriptor misuse remain fatal.

## Versioning

`PROTOCOL_VERSION = 8` with `MIN_PROTOCOL_VERSION = 1`. Version 2 adds the
typed `Error` message and the shared endpoint allowlist, version 3 the
data-storage frame family, version 4 the message registry plus the advisory
`Cancel`, version 5 the Windows `WorkerHello` spawn proof, version 6 the
Linux direct UDP and TCP worker operations, version 7 the Unix
fixed-router-file read family (types 46 and 47), and version 8 the
data-storage Sybil report list family (`DataStorageListRequest` 48,
`DataStorageListReply` 49) plus the enlarged 96-byte private-input selector
ceiling. Versioning is per type: a frame carrying a type whose `minVersion`
is newer than its header is rejected with `UnsupportedVersion` instead of
being interpreted with older semantics, and a header outside `1..8` is
rejected. Version-6/7 private-input frames retain their original 62-byte
request and 8258-byte reply ceilings; larger selectors or replies require
version 8. A version-7 worker therefore fails closed on a v8 listing frame
or an oversized private-input frame instead of ignoring or reinterpreting
it. There is no downgrade or "best effort" mode. New senders emit version 8.
The OpenBSD `imsg` adapter cannot carry a frame above `MAX_IMSGSIZE`
(16 KiB), so the 32 KiB `RouterStorageRequest` ceiling is a POSIX
`SOCK_SEQPACKET`/Windows capability; a future imsg backend must chunk or the
operation must stay below that bound.

The v8 list request is `u32 generation | u8 kind` (kind 16 = SybilReport,
5-byte ceiling). The reply is `u8 status | u8 kind | u32 generation |
u16 count | u8 truncated | u8 reserved(0)` followed by `count` `u64`
epochs, newest-first and strictly descending, with a ceiling of
`10 + 8 * 1024` bytes. Non-Ok replies carry no epochs and `truncated=0`.
The worker scans at most 4096 directory entries and returns at most 1024
validated entries. The client correlates request ID, type, kind and
generation; an uncorrelated/malformed reply retires the channel and an
ambiguous list is never replayed.

## OpenBSD native adapter

Production Unix workers use `SOCK_SEQPACKET`. The separate
`privsep/OpenBSDImsg.{h,cpp}` adapter carries the same encoded frame
using OpenBSD [`imsg`](https://man.openbsd.org/imsg_init.3). The
16 KiB `MAX_IMSGSIZE` ceiling includes the imsg header. An 8 KiB
log record fits, but some storage operations exceed that ceiling.
There is no automatic transport switch or chunking.

OpenBSD [libutil](https://github.com/openbsd/src/blob/master/lib/libutil/imsg-buffer.c)
writes using `sendmsg` without `MSG_NOSIGNAL`. A process that adopts
this adapter must handle or ignore `SIGPIPE` before sending. The adapter
leaves process-wide signal handling to its owner. The production Unix
channel uses `MSG_NOSIGNAL`.

`ImsgChannel::AdoptValidated()` requires a connected, idle `AF_UNIX`
stream or sequenced-packet socket with the expected peer UID from
`getpeereid`. It rejects listeners, EOF and pending input, including
a single byte of a partial frame. Adoption sets `FD_CLOEXEC`,
nonblocking mode and the `Endpoint` enforcement policy, matching the
portable channel's refusal budget and descriptor policy. Descriptor
passing uses `imsgbuf_allow_fdpass` with at most one
registry-authorized descriptor. Ownership transfers on successful
compose. The receiver detaches a descriptor with `imsg_get_fd`, marks
it close-on-exec and closes it on rejection. The outer imsg type must
be zero and its ID must equal the request ID of the enclosed project
frame, including on the recoverable-frame-fault path before a typed
`Error` denial. Peer authentication uses the connection credentials.
The sender-supplied imsg PID provides no identity proof.

A send first attempts a nonblocking write. A successful return from
`imsgbuf_write` can leave unsent data. The adapter checks the queue
and waits for `POLLOUT` before retrying against the original deadline.
A zero budget permits one attempt. Failure after compose closes the
channel because delivery is uncertain. Receive checks buffered frames
before polling. A timeout preserves a partial frame. EOF, an
unattributable frame, a malformed imsg envelope or a descriptor policy
error beyond the endpoint budget closes the channel and discards
buffered data and descriptors; attributable endpoint faults are
answered once within the shared budget.
`test-privsep-openbsd-imsg` covers the adapter in the manual OpenBSD
lane. Current changes await execution.

## FreeBSD storage records

The experimental FreeBSD path creates a connected local sequenced
packet pair with `LOCAL_CREDS_PERSISTENT` on both endpoints. The receiver
checks each record's `SCM_CREDS2` payload, including the space for the
supplementary group list, against the expected peer identity. A timeout,
an incomplete record and a missing credential have different meanings.
Only a timeout permits a normal idle poll. A record must end with
`MSG_EOR`. Unexpected descriptor transfer is a protocol failure.
See [unix(4)](https://man.freebsd.org/cgi/man.cgi?query=unix&sektion=4).

The launcher supplies the channel as descriptor 3 and the directory as
descriptor 4. A one-use launch record is consumed before entering
capability mode. The channel transports requests for fixed router files
or named artifact classes. No runtime message can replace the inherited
directory. A restart must repeat peer and rights checks. The local TUI
uses its own authenticated pathname stream. A successful TUI handshake
provides no evidence about the storage channel.

## Platform mechanism comparison

| Requirement | OpenBSD | Linux | Windows |
|---|---|---|---|
| Local transport | UNIX `SOCK_SEQPACKET` (implemented); native `imsg` adapter prepared/tested in CI | UNIX `SOCK_SEQPACKET` (implemented) | Local message-mode Named Pipe (`PIPE_TYPE_MESSAGE`, `PIPE_REJECT_REMOTE_CLIENTS`) implemented with random per-spawn names, server-authenticated connect, listener re-arm and cancel/drain hardening; opt-in log and fixed-storage workers plus the supervisor use it |
| Peer identity | `getpeereid(3)` at adoption (implemented) | `SO_PEERCRED` at adoption plus a spawner-set per-frame `SCM_CREDENTIALS` expectation (uid/gid/pid, root-parent allowance) | Client PID/session, low mandatory integrity, token user SID and exact AppContainer SID (required for AppContainer roles) via `AcceptBound`; it reads one bounded first frame before impersonating the client to inspect the token, reverts, and validates the already-read role/nonce `WorkerHello` |
| Message boundaries | `SOCK_SEQPACKET`; imsg adapter preserves versioned frame | `SOCK_SEQPACKET` | One message-mode pipe message per versioned frame |
| Descriptor transfer | `SCM_RIGHTS` for `ConfigureLogFd`; the disabled OpenBSD on-demand torrent-storage broker path would receive its root as inherited fd 4 (directories are not sent through `sendfd` after pledge); pre-created reservations use preconfigured channels | `SCM_RIGHTS` for `ConfigureLogFd`; Linux router storage passes a validated root descriptor | Three NUL standard handles are the only inherited handles. After authentication, `DuplicateHandle` grants the log file or fixed-file handles with operation-specific mapping rights |
| Process supervision | `waitpid`, signals; separate supervisor process for log worker (implemented) | eager `pidfd` preferred, `waitpid` fallback; separate supervisor process (implemented) | `WindowsWorkerSupervisor` owns one role, generation-fenced pipes, AppContainer/restricted-token spawn, Job Object stops and the shared restart ladder; opt-in log and fixed router storage are wired |
| OS capability policy | The log worker pledges `stdio`. The supervisor uses `stdio proc`. Storage grants access to the verified root. The on-demand storage broker is disabled. | The log supervisor permits only `AF_UNIX` socket creation. A file worker then denies all new sockets. Storage and logging require Landlock. Optional direct UDP and TCP workers own sockets separately. | `WindowsIsolation.cpp` selects a role-specific AppContainer or restricted token. `SpawnWindowsWorker` enforces the role, root, Job Object and mitigation settings. Runtime testing remains pending. |
| Backpressure | Bounded send timeout (1 s); close and drop on failure; no file fallback; logger queue capped and counted | Same | Overlapped I/O deadlines; oversized message closes the pipe before a tail can become a second frame |
| Fallback to insecure IPC | None; failure is fatal | None; failure is fatal | None; failure is fatal |

The public Windows APIs are preferred over undocumented ALPC. No worker IPC
uses TCP. The UNIX implementation deliberately fails if `SOCK_SEQPACKET` is
unavailable instead of silently switching to a weaker channel; Windows uses a
local message-mode Named Pipe with an explicit DACL.

## See also

- [process capabilities](process-capabilities.md)
- [privilege separation](privilege-separation.md)
- [windows worker ipc](windows-worker-ipc.md)
- [storage worker](../torrent/storage-worker.md)
- [tui ipc](../tui-ipc.md)

### Single-flight data-storage reply authority

A valid frame envelope does not answer a request by itself. The data-storage
client correlates reply type, decoded payload, request ID, worker generation
and artifact kind. Typed Error also names the pending operation. A mismatch
retires the channel/worker before another request; otherwise the actual reply
could remain queued and corrupt every subsequent transaction. Ambiguous
writes/removes are not replayed. A correlated wire Busy keeps a channel usable;
client LastStatus Busy also covers local admission/transport failure and does
not establish health. These checks are Implemented / static with a negative
source contract; malformed-worker live injection remains pending coverage.
## Runtime artifact transactions

The existing DataStorageRequest envelope and the one-frame payload for
classes 1 through 3 are unchanged. Older workers refuse the additional
classes. Upgrade daemon and worker together. No on-disk conversion is required.

| Kind | Canonical name | Target relative to the data root | Maximum bytes |
|---|---|---|---|
| 4 | base32 identity | `tags/<name>.tags` | 4096 records of 68 bytes |
| 5 | base32 identity | `addressbook/b<first>/<name>.b32` | 16 KiB |
| 6 | `addresses.csv` or `addresses.csv.previous` | `addressbook/<name>` | 32 MiB |
| 6 | `deleted.txt`, `entry-sources.txt`, `notes-v1.txt`, `private-v1.txt` or `merge-conflicts.txt` | `addressbook/<name>` | 64 KiB, 1 MiB, 64 KiB, 64 KiB or 512 KiB respectively |
| 7 | base32 subscription hash | `addressbook/etags/<name>.txt` | 16 KiB |
| 8 | `subscriptions.txt` | `subscriptions.txt` | 64 KiB |
| 9 | `network-plan-v1` | `network-plan-v1` | 128 |
| 10 | `managed-<id>.profile` | same name in data root | 1,024 |
| 11 | `managed-<id>.identity` | same name in data root | 4,096 |
| 14 | `i2pcontrol.passwd` | `i2pcontrol.passwd` | 1,024 |
| 15 | `blocklist-sybil.txt` | `sybil-analysis/blocklist-sybil.txt` | 1 MiB |
| 16 | canonical `sybil-<uint64>.txt.gz` (no leading zero except `0`) | `sybil-analysis/results/<name>` | 1 MiB |
| 17 | `router.blindcache.dat` | `router.blindcache.dat` | 64 KiB |

The managed ID is 32 lowercase hexadecimal characters. Identity creation
refuses replacement. Neither managed class grants deletion. Sybil
artifacts are chunk-framed, write private owner-only `sybil-analysis` and
`sybil-analysis/results` directories after no-follow validation, and
use protocol v8 listing for reports. The worker pre-creates both
directories before sandboxing and synthesizes `SYB0` only for `ENOENT`
at the exact blocklist leaf; an existing file containing `SYB0` is
rejected. Reports have no absence marker. Direct mode validates the same
nested directories and treats a missing results directory as an empty
list; any installed artifact capability without a matching lister fails
closed instead of scanning locally.

An empty payload always requests removal. New writes carry two big-endian
u32 fields for total length and byte offset followed by the next 8192 bytes
or the exact remainder. Two zero fields encode an empty state file for
classes 6 and 8. The client holds the channel through every reply under
one five-second budget. A worker stages at most one replacement, binds
it to the name, kind, total and consecutive request IDs, and publishes
only the complete final chunk. Offset zero starts a new replacement.
A failed or ambiguous operation is never replayed automatically.

## Registered private inputs

On Linux and OpenBSD, `privsep.artifacts` also routes `ReadPrivateLeaf`
through the data worker. It requires `privsep.enabled` and worker support.
Both options default to false. Unsupported combinations fail daemon
initialization. V6 types 35 and 36 forbid attached descriptors.
Upgrade both ends together. An older endpoint cannot serve these reads.
Direct mode keeps the original filenames and contents.

| Read class | Selector relative to the data root | Maximum bytes |
|---|---|---|
| 1 | `lease-access` | 512 |
| 2 | `managed-server-ports` | 1,024 |
| 3 | `managed-<id>.profile` | 1,024 |
| 4 | `managed-<id>.identity` | 4,096 |
| 5, 6 | `sam.auth`, `i2cp.auth` | 8,192 |
| 7, 8, 9 | `sam.crt`, `i2cp.crt`, `tunnel.crt` | 65,536 |
| 10, 11, 12 | `sam.key`, `i2cp.key`, `tunnel.key` | 16,384 |
| 13 | `family/<local-family-name>.key` | 16,384 |
| 14 | `ri-<hash>` | 4,096 |
| 15 | `pp-<hash>` | 16,384 |
| 16 | `tunnel-filter.b32` | 16,384 |
| 17, 18 | `addressbook/notes-v1.txt`, `addressbook/private-v1.txt` | 65,536 |
| 19 | `traffic-history-v1` | 392 |
| 20 | `family-membership-v1` | 101 |
| 21 | `i2pcontrol.passwd` | 1,024 |
| 22 | `sybil-analysis/blocklist-sybil.txt` | 1 MiB |
| 23 | `sybil-analysis/results/sybil-<uint64>.txt.gz` | 1 MiB |
| 24 | `router.blindcache.dat` | 64 KiB |
| 25 | `destinations/<52-character base32 hash>.<type>.dat` | 512 |

For class 15, `PP00` identifies a missing profile shard or file under
a validated profile root. The worker rejects that marker as stored file
content. A missing root, failed inspection, wrong owner, unsafe link or
failed read cannot authorize a fresh profile. Reading a missing shard
does not create it. Upgrade the worker and its client together.

Class 25 needs the version 8 selector limit. The complete selector
occupies 71 bytes. The last base32 character is `a` or `q`. Type `0`
requires a 512-byte public/private pair. Types `4`, `5`, `6` and `7`
use 64 bytes. Type `4` also accepts the prior 512-byte layout with
32-byte fields at offsets 0 and 256. The consumer checks the key
pair before installing the decryptor. Other numeric write names
cannot be used to request private key material.

The worker and direct reader return `DK00` only for a missing final
leaf beneath validated directories. A stored marker, invalid size,
wrong owner, unsafe link or access error prevents loading that key
section. A failed read cannot trigger automatic replacement. Kind 3
creates a new leaf only if the name is still free. Explicit removal
requires separate authority. Kind 11 also requires an unused name and
has no removal operation. On an uncertain result, stop the affected
service and inspect the state before trying to create anything.

Family enrollment uses private read class 20 and artifact kind 13.
The file contains ASCII `FAM1`, the local family name (1 to 32 bytes),
a colon and the 64 lowercase hex characters of the SHA-256 digest of
the installed DER certificate. No newline, private key or signature is
stored. The data worker synthesizes `FAM0` only when the file is absent.
A short existing file cannot impersonate absence. Removal deletes the
reference and keeps the installed credentials. Older releases ignore
this reference. Clear it before downgrading to avoid accidental reuse
on upgrade. The configured `family` option has separate precedence.

Kind 14 is the fixed `i2pcontrol.passwd` leaf for the native hashed
I2PControl credential. Its write is atomic with private permissions and
requires a nonempty record of at most 1,024 bytes. Read class 21 returns
the same leaf. The worker synthesizes the four-byte `I2P0` marker only
for `ENOENT` at that fixed leaf; an existing regular file containing
`I2P0` is rejected so a stored file cannot spoof absence. The worker
cleanses incomplete staged credential bytes and its reply buffer. The
I2PControl TLS certificate/key pair remains separately
operator-provisioned; only the hashed credential uses kinds 14 and 21.
In delegated storage mode the certificate/key pair is read-only and must
be pre-provisioned before startup. Only direct storage mode may create a
new self-signed pair when both leaves are absent; existing or partial
pairs are never overwritten, replaced or completed.

Classes 22 and 23 select Sybil artifacts. Class 22 is the fixed
`sybil-analysis/blocklist-sybil.txt` leaf and synthesizes `SYB0` only for
`ENOENT` after both parent directories validate (a stored `SYB0` file is
rejected). Class 23 requires a canonical
`sybil-analysis/results/sybil-<uint64>.txt.gz` selector with no leading
zero except `0`; missing reports are refused, not synthesized. Both
intermediate directories must be real no-follow directories owned by the
worker/root and deny group/world writes; files are nonempty singly linked
worker-owned entries with no group/other permissions and stable reads.
Direct-mode `ReadPrivateLeaf` validates the same relative path components
before opening the final leaf. Selector length is at most 96 bytes in
version 8; legacy v6/v7 frames remain limited to 49-byte selectors.

Kind 17 is the fixed `router.blindcache.dat` leaf for the bounded
Java-format blind-data cache; it may contain secret blinding material,
uses chunk framing and private atomic replacement, and read class 24
returns the same leaf with a 64 KiB cap. The worker synthesizes the
four-byte `BLC0` marker only for `ENOENT` at that leaf and rejects an
existing regular file containing `BLC0`, so a stored file cannot spoof
absence. Direct reads require a regular singly linked private leaf with
no-follow checks and cleanse the returned buffer; an installed artifact
capability without a reader fails closed instead of falling back to the
direct leaf. NetDb loads the file only after `Start()` establishes
storage readiness, treats damage as fail-closed (memory-only for that
generation and no overwrite), writes coalesced dirty revisions on its
maintenance thread outside the cache lock, and performs no write from
`Stop()` or the destructor.

Traffic history uses artifact write/remove kind 12 and read class 19
with one fixed private filename. The optional v1 record is exactly 392
bytes. It starts with ASCII `OIH1` followed by the unsigned UTC Unix
six-hour interval index at the right edge of the chart. The remaining
32 triples hold 16 six-hour then 16 daily averages, oldest first, in
received, sent and transit bytes per second. Integers are unsigned
32-bit big-endian. Three all-ones words represent a missing sample.
Partial sentinels are invalid. Rates saturate at 4,294,967,294 B/s.
Read class 19 returns the four-byte marker `OIH0` only for an absent
leaf. Existing files must have the full length. A rejected or interrupted
read leaves the previous file untouched. No migration is needed on
installations without a record.

Read class numbers are independent of write kinds. The worker checks
the entire selector against the requested class. The family class
uses a fixed directory, opened separately without following links.
For classes 1–13 provision a regular, nonempty, singly linked file readable by the worker,
owned by its UID or root, with no group or other permissions. The family
directory must have a trusted owner and deny group and other writes.
Operator updates should use atomic replacement.

Classes 14 and 15 select worker-owned cache files. The selector encodes
a canonical 44-character I2P base64 identity with padding. The worker
decodes and re-encodes the hash before deriving the directory, shard
and leaf from the same layout as write kinds 1 and 2. Reads and removals
never create missing directories. Directories and regular single-link
files must belong to the worker and deny group and other writes.
At worker startup the data root must already exist and belong to the
worker UID. Missing top-level cache directories are provisioned before
the sandbox. Shards are created on the first write. Legacy worker-owned
0755 directories and 0644 cache entries remain usable. Group-writable
directories fail the check. Private input classes 1–13 retain their
stricter file mode checks.

On startup and stored visits the core checks that the discovered path
matches the expected shard. It verifies the returned RouterInfo and
matches its identity. Lazy reload also requires the same publication
time. A failed read or an unsupported selector does not authorize
deletion. After a successful read the core may request typed removal of
an invalid descriptor. Profile expiry uses the same typed removal path
as before, including when a worker is unavailable. These operations
require exclusive ownership of the data directory. Removal targets the
canonical name and does not compare the file with a prior snapshot.

* `ReadPrivateInput` (35) carries big-endian generation and byte offset
  (u32), read class (u8) and a u32-length selector of at most 96 bytes.
  The request payload ceiling is 109 bytes (v8); legacy v6/v7 frames
  retain the 49-byte selector / 62-byte request ceiling.
* `PrivateInputReply` (36) echoes the request ID and complete payload,
  then appends total size (u32) and 8,192 bytes or the exact remainder.
  The reply payload ceiling is 8,305 bytes (v8; legacy v6/v7 retains
  8,258 bytes). Zero size without data refuses the read.

An initial offset of zero starts a fresh snapshot from one descriptor.
The worker checks size, mode, owner, link count, timestamps and EOF.
Each continuation requires the same selector, exact next offset and
consecutive request ID. The client shares one five-second exchange
deadline across chunks. A corrupt reply or transport failure retires
the channel. A failure never delivers a partial view to the consumer,
replays the operation or opens the file in the core. Callbacks run
after unlocking so a TLS chain consumer can request its key. The
worker and core clear their transaction buffers after use. The core
still receives and parses the plaintext.

### Persistence inventory and limits

| Artifact | Delegation under this option | Remaining core activity |
|---|---|---|
| RouterInfo cache and peer profiles | Write and removal through kinds 1–2 and reads through classes 14–15 | Directory enumeration, profile expiry metadata, parsing and validation |
| Destination keys | Class 25 reads, kind 3 creation and explicit removal | Selection, pair verification and use in memory |
| Garlic tags, address book, subscriptions | Typed updates through kinds 4–8 | Loading, parsing and lookup |
| Network plan | Kind 9 publication | Bootstrap read before worker startup |
| Managed tunnels | Creation and updates through kinds 10–11 and registered reads | Profile enumeration, parsing and activation |
| Client credentials, service TLS, family signing | Registered reads of operator-provisioned data; I2PControl hashed credential through kind 14/class 21 | Verification, key use, KDF and public trust anchors; delegated TLS certificate/key pair must be pre-provisioned (direct mode creates only an absent pair and never replaces one) |
| Lease access | Explicit import of the fixed input | Volatile key ring and revocation. Removing a ring entry leaves the operator file intact |
| Operator-named tunnel keys | No arbitrary path operation | Provision existing files for direct reads |
| Fixed router files, torrent state and logs | Separate options and workers; v7 fixed-file reads serve router startup and signer | Their own bootstrap, recovery and platform limits apply |

This inventory describes routing at the API boundary. It does not
remove general filesystem access from the core. The Linux and OpenBSD
fixtures exercise private inputs through an actual child. Execution
and operating-system enforcement require manual validation on the target host.

## Storage cancellation and request ordering

The POSIX router, torrent and data storage loops start their request
sequence at the acknowledged configuration ID. A valid operation
suppressed by advisory cancellation consumes its own ID. Repeating
that ID cannot perform the mutation. Late advice about a consumed ID
cannot replace pending advice for a newer operation. Only one future
cancellation is retained. The data worker clears incomplete artifact
state on cancellation and correlates Busy with the requested kind.
The private input reader shares the sequence and retires its snapshot.
This does not cancel already executing work or authorize replay on a
replacement channel. Windows file delegation has a separate loop.

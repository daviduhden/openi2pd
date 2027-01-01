<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: threat model.

Documents project documentation.

-->

# Privilege-separation threat model

This analysis covers the current tree and the target architecture.
The [process inventory](process-capabilities.md) distinguishes active
workers from proposed roles. The current policy changes still require
platform-specific runtime testing.

## Security objectives and assumptions

The defenses aim to preserve key confidentiality, keep remote and
persisted input from escalating into arbitrary file, process or network
authority, confine delegated roles to their declared operations, and keep
administrative control local and typed. The model assumes a trusted host
kernel, a private service account and data directory, and a platform
sandbox that is installed successfully or refuses the role. It does not
assume that same-UID processes are hostile to each other, that the host
is uncompromised, or that I2P alone provides anonymity against
applications, peers or traffic analysis. A compromised core remains a
high-impact failure until the migration removes its combined network and
persistent-write authority.

## Assets

- Router long-term private keys and destination keys.
- Session keys, ratchet state and nonces.
- Router identity and anonymity sets.
- netDb, RouterInfo, LeaseSets and peer profiles.
- Logs (may contain peer addresses and operational metadata).
- TUI administrative channel.

## Adversaries

1. Remote peer sending malformed NTCP2/SSU2/I2NP data.
2. Malicious persisted RouterInfo/LeaseSet/SU3/profile.
3. Local same-UID process (already inside the key trust boundary).
4. Compromised network worker.
5. Compromised storage worker.
6. Compromised router core.
7. Malicious TUI/IPC client.
8. Resource-exhaustion attacker.

## Scenario matrix

| Scenario | Attacker capabilities | Lateral movement | Secrets exposed | Current containment | Residual risk |
|---|---|---|---|---|---|
| Network worker compromised by packet | Network sockets, parser memory, IPC to core | Can send malicious normalized events to core; cannot write files under the Linux policies | Session keys in worker if not moved; no long-term keys if crypto split | Opt-in Linux direct SSU2 UDP and NTCP2 TCP workers exist with Landlock/seccomp; other transports and network I/O remain in the core | Core and network still share other sockets; live Java/NAT/relay and full core network split pending |
| Storage worker compromised | Files under a delegated root and an IPC channel | May modify data or return malformed records to the core | Potentially every file allowed by the OS under that root, including private inputs | Typed operations constrain ordinary requests. Linux seccomp and OpenBSD pledge restrict new sockets. Landlock or unveil limits the Unix filesystem scope. | Sharing a broad directory between roles increases exposure. A protocol allowlist alone cannot constrain a compromised worker. |
| Router core compromised via I2NP | Routing state, network, files and IPC clients | Can exercise remaining direct access as well as typed requests | Keys held in the core and tunnel or session material | Selected operations can run in restricted processes | The core still combines network and persistent-write capabilities. |
| Admin IPC compromised | TUI socket (0600, same UID), bounded requests | Status/log/directory reads; closed typed administration commands listed in [TUI IPC](../tui-ipc.md) | Public status/log data, operational metadata | Bounded protocol, fixed daemon-owned command queue, UID/pipe DACL check, closed typed admin set; live configuration uses preview-bound one-time CSPRNG tickets limited to bandwidth/share/notransit/loglevel and never writes configuration files; no generic config/path/URL/file/command operation | Logs/metadata disclosure and operational changes by same UID |
| Log supervisor compromised | Control channel and child lifecycle | Can disrupt logging | Log records in transit and any data accessible to the service account | OpenBSD pledges `stdio proc`. Linux restricts new sockets to `AF_UNIX`, drops capabilities and sets no-new-privileges. | Linux retains fork, exec and service-account filesystem rights. Its local sockets can reach other services allowed by that account. |
| Log worker compromised | Configured file descriptors or local logging interface | Can interfere with the configured log | Records submitted by the core | OpenBSD pledges `stdio`. Linux file logging blocks new sockets and grants no Landlock write path. Linux syslog retains local socket creation. | The worker can affect its existing descriptors. Append flags, redaction and the size budget describe normal operation and provide no tamper-proof audit trail. |
| Malicious IPC messages | Frame injection on inherited channel | Type confusion, oversized allocation, command injection | Depends on worker | Protocol v8 registry-driven framing, typed `Error`, exact lengths, per-endpoint role/descriptor policy, strictly increasing storage request IDs, generation fencing, fallible path encoders, peer UID and revalidated adopted channels; v7 adds bounded fixed-router-file reads with echoed generation/file ID and no descriptors; v8 adds bounded data-storage Sybil report listing (types 48/49, 4096 scan/1024 return) and a 96-byte private-input selector with legacy v6/v7 fences; OpenBSD imsg adapter preserves the frame checks up to its 16 KiB frame limit | Fuzzing and live cross-UID validation pending |
| Queue saturation | Flood of log records/IPC | Memory/CPU pressure, dropped logs | None directly | Bounded frame/text; 1 s sink send timeout closes the channel on backpressure; logger queue capped at 8192 records with 8192-byte truncation and a dropped counter | No disk quota; cumulative drop counter is not surfaced to every administrative client |
| Worker crash or restart | Loss of a worker or supervisor | Restart storms or missing service | Loss of log records | Linux limits consecutive restart attempts. OpenBSD can promote a single preconfigured reserve and cannot replace a dead supervisor under the runtime policy. | Exhaustion can stop logging. Storage and network workers have separate failure handling. |

## Data classification and persistence

| Class | Examples | Minimum handling |
|---|---|---|
| Secret key material | router identity/private keys, destination/LeaseSet private and PSK material, session/ratchet keys, OTR/OpenPGP/mail/IRC credentials | Private owner-only storage, no logs/UI/export/backup defaults, cleanse temporary buffers, fail closed on missing provider or unsafe link/mode/DACL |
| Private user data | address book, contacts/drafts, torrent comments/ratings, logs describing activity, Android app data | Data minimization, explicit retention/backup guidance, private directories and provider-scoped SAF/app storage; no telemetry or remote assets |
| Operational state | netDb RouterInfo/LeaseSets/profiles, tunnel/torrent state, tracker history, Sybil artifacts | Bounded typed storage operations, atomic recoverable replacement, generation fencing, reject malformed/linked/foreign targets |
| Public/wire data | RouterInfo/LeaseSets, I2NP, tracker/peer metadata, signed reseed bundles | Untrusted input validation before trust, no authority from a peer name/address, preserve protocol bounds |

## Component failure consequences

- **Core failure/compromise**: high impact (network + persistent writes +
  long-term keys); workers can constrain delegated operations but do not
  contain a compromised core. Migration of remaining state is the primary
  remediation.
- **Storage worker failure/compromise**: confined to its delegated root and
  typed operation vocabulary; no external sockets; malformed replies are
  refused and ambiguous writes are never replayed.
- **Network/crypto worker failure**: limited to its declared sockets or
  signing/verification transcript; a failure stops only that role and never
  causes fallback to an unsandboxed replacement.
- **Log worker/supervisor failure**: bounded backoff/reserve promotion;
  logging loss is counted and never triggers a direct core file fallback.
- **Admin IPC failure/misuse**: only closed typed operations and bounded
  fields; no generic shell/path/config writer. Same-UID local access remains
  inside the trust boundary.
- **Resolver/name failure**: explicit error; no system-DNS fallback for
  `.i2p`/b32/b33/internal names. Application-only I2P services have no
  silent clearnet route.

## Key-flow constraints

- Long-term keys must not be sent to the network worker.
- A crypto worker must not expose arbitrary signing/decryption: requests carry
  key role, operation, context and expected output format.
- Storage must not expose generic paths; operations name resources by type and
  validated identifier.
- Logs and admin responses must never include private keys, nonces, tags or
  raw key material. Log senders and workers redact a bounded set of known
  field names. Arbitrary free text can still contain secrets.

## Failure and denial of service

- IPC frames are capped at 64 KiB and text at 8 KiB.
- Unix log configuration and its readiness probe share a five-second
  deadline per channel. Each receiver also limits its initial wait for
  configuration. This bounds IPC waits. Disk operations can still block.
- Logging is asynchronous in the core; records pass through the supervisor to
  the log worker. A blocked worker can consume the logger queue but must not
  block packet processing. The dedicated bounded per-worker queue is still
  pending.
- A serving endpoint may answer attributable faults with a bounded
  number of typed errors. Fatal channel or credential failures end
  the exchange. A missing write acknowledgment does not establish
  that a write failed. Inspect state before retrying.
- The [supervisor lifecycle](privilege-separation.md) depends on the
  operating system. Once replacements are exhausted the daemon may
  continue without log delivery. The core never takes over writing a
  failed Unix worker's file.

## Out of scope / limitations

- The [OpenBSD `proc` promise](https://man.openbsd.org/pledge.2) permits
  `fork`. The application blocks later launches through its own helpers.
  The kernel denies execution of a new image after the final pledge.
- Storage workers check directory identity before calling `unveil`.
  Changing a parent directory between those calls could change the
  grant. Protect the full path against replacement.
- The [Linux worker filters](process-capabilities.md#linux-mechanisms)
  cover specific metadata calls. Existing descriptors and new kernel
  interfaces need separate review. A file log worker cannot remove
  `O_APPEND` with `F_SETFL`, but another process can still change a
  shared open file description.

- Same-UID local processes remain inside the trust boundary; process separation
  protects against remote compromise escalation, not against a local attacker
  who can read the data directory.
- The Android UI, `:router` and `:torrent_storage` processes share a UID.
  The dedicated `:su3_verifier` service requests an isolated process.
  UID, lifecycle and recovery behavior still require device evidence.
- Windows has optional log, fixed-file storage and signed reseed
  verification workers. Service-account permissions, AppContainer and
  LPAC behavior still need runtime evidence.
- No dynamic test has demonstrated that pledge/unveil policies are complete.
- No current-revision test has validated the signed address-book action
  review queue, Android isolated SU3 service, Linux log read confinement
  or Windows supervisor lifecycle changes.

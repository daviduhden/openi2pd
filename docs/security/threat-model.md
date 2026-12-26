<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: threat model.

Documents project documentation.

-->

# Privilege-separation threat model

Scope: current tree and target multiprocess architecture. This is a static
analysis; no OpenBSD/Windows/Android capability tests have been executed.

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
| Storage worker compromised | Files under delegated data root, IPC to core | Can return malicious RouterInfo/LeaseSets/profiles or fixed router files and a credential artifact; cannot open Internet if pledge/seccomp enforced | Only delegated payload/metadata files, four fixed router files, the `i2pcontrol.passwd` record, bounded Sybil report/blocklist files and the private `router.blindcache.dat` blind-cache leaf | Opt-in router-storage (v7 fixed-file reads and writes), data-storage and torrent payload/state workers exist; crypto signer and reseed verifier are separate Linux roles; I2PControl kind 14/class 21, Sybil kinds 15/16/classes 22/23 and blind-cache kind 17/class 24 reject spoofed `I2P0`/`SYB0`/`BLC0` absence and cleanse staged/pending buffers | Core still has broader filesystem authority; full netDb/profile/key migration pending |
| Router core compromised via I2NP | Routing state, IPC clients | Request storage/network operations through typed APIs; cannot directly access both if policy enforced | Keys if held in core; tunnel/session material | **Not implemented** | Core still combines network and persistent-write capabilities |
| Admin IPC compromised | TUI socket (0600, same UID), bounded requests | Status/log/directory reads; closed typed administration commands listed in [TUI IPC](../tui-ipc.md) | Public status/log data, operational metadata | Bounded protocol, fixed daemon-owned command queue, UID/pipe DACL check, closed typed admin set; live configuration uses preview-bound one-time CSPRNG tickets limited to bandwidth/share/notransit/loglevel and never writes configuration files; no generic config/path/URL/file/command operation | Logs/metadata disclosure and operational changes by same UID |
| Supervisor compromised | Worker lifecycle/control channel; no log file handle | Can stop/restart log worker | Log metadata/records in transit | Implemented process separation; OpenBSD policy has no network/path access. Linux uses capability-only bootstrap (no-new-privs + capability drop) so exec'ed children can apply their delegated role policy; it does not install an inherited Landlock/seccomp domain | Same-UID supervisor; fork/exec retained for log restarts; Linux supervisor has no enforced network/write domain |
| Malicious IPC messages | Frame injection on inherited channel | Type confusion, oversized allocation, command injection | Depends on worker | Protocol v8 registry-driven framing, typed `Error`, exact lengths, per-endpoint role/descriptor policy, strictly increasing storage request IDs, generation fencing, fallible path encoders, peer UID and revalidated adopted channels; v7 adds bounded fixed-router-file reads with echoed generation/file ID and no descriptors; v8 adds bounded data-storage Sybil report listing (types 48/49, 4096 scan/1024 return) and a 96-byte private-input selector with legacy v6/v7 fences; OpenBSD imsg adapter preserves the frame checks up to its 16 KiB frame limit | Fuzzing and live cross-UID validation pending |
| Queue saturation | Flood of log records/IPC | Memory/CPU pressure, dropped logs | None directly | Bounded frame/text; 1 s sink send timeout closes the channel on backpressure; logger queue capped at 8192 records with 8192-byte truncation and a dropped counter | No disk quota; cumulative drop counter is not surfaced to every administrative client |
| Worker crash/restart | Kill worker or supervisor | Supervisor restart storms, missing service | Logs if log worker dies | Supervisor owns/restarts log worker with exponential backoff, eight-attempt cap and stable reset; without the sandbox the core can replace a dead supervisor; under the OpenBSD runtime policy it cannot exec a replacement supervisor | Exhaustion stops logging; no core compromise protection; router/network/crypto workers not under one supervisor |

## Key-flow constraints

- Long-term keys must not be sent to the network worker.
- A crypto worker must not expose arbitrary signing/decryption: requests carry
  key role, operation, context and expected output format.
- Storage must not expose generic paths; operations name resources by type and
  validated identifier.
- Logs and admin responses must never include private keys, nonces, tags or
  raw key material.

## Failure and denial of service

- IPC frames are capped at 64 KiB and text at 8 KiB.
- Logging is asynchronous in the core; records pass through the supervisor to
  the log worker. A blocked worker can consume the logger queue but must not
  block packet processing. The dedicated bounded per-worker queue is still
  pending.
- A worker that fails protocol validation exits; the supervisor restarts the
  log worker. When the OpenBSD runtime sandbox is active, the core has no
  `exec` capability and does not replace a dead supervisor; it retains `proc` only for bounded reaping/signalling.
- Restarts use bounded backoff. The separate supervisor owns the log worker;
  outside the OpenBSD runtime sandbox the core can replace a dead supervisor.
  Exhausting the attempts leaves logging stopped with no file fallback.
  Network, storage and crypto workers are not all under the same
  supervisor; OpenBSD pre-created workers and Linux exec-based workers
  use distinct lifecycle paths, and Windows daemon wiring remains pending.

## Out of scope / limitations

- Same-UID local processes remain inside the trust boundary; process separation
  protects against remote compromise escalation, not against a local attacker
  who can read the data directory.
- Android ART/JNI process model is not equivalent to desktop process
  separation. The same-UID `:router`, `:torrent_storage` and isolated
  `:su3_verifier` services provide crash/storage boundaries, not full
  privilege separation; the isolated SU3 service is device-pending.
- Windows AppContainer, restricted-token, named-pipe and supervisor
  primitives exist statically, but no production Windows worker route or
  live cross-user/AppContainer evidence has been recorded.
- No dynamic test has demonstrated that pledge/unveil policies are complete.
- No current-revision test has validated the signed address-book action
  review queue, Android isolated SU3 service, Linux log read confinement
  or Windows supervisor lifecycle changes.

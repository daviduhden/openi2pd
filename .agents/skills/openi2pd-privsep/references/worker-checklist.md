<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd worker and IPC checklist.
-->
# Supervisor, worker and IPC checklist

Use with `SKILL.md`. It does not replace the architecture document.

## Current boundary

| Component | Real process? | Capability | Status |
|---|---|---|---|
| Core `i2pd` | yes | network + persistence + keys | monolithic |
| Log worker | yes | one log sink / syslog only | implemented; historical Linux runtime evidence only |
| Supervisor | yes | worker lifecycle + log forwarding | implemented for log; fork/restart tests pending |
| Storage worker | opt-in exec | bounded payload/metadata/DHT operations | implemented statically; Linux/OpenBSD negative tests pending |
| Router-storage worker | opt-in exec | read/write four fixed router files under the state root | implemented statically; `privsep.routerstorage` tests pending |
| Network worker | Linux opt-in | selected direct SSU2/NTCP2 sockets | remaining network operations stay in the core |
| Signing and verification | opt-in roles | restricted signer and reseed verification | general key custody stays in the core |
| TUI server | thread in core | local IPC | no process boundary |
| Android router service | separate `:router` process | native router and private state under app UID | no UID boundary with the UI |
| Android SAF broker | separate `:torrent_storage` process | app-private document/tree authority | implemented statically; device/provider tests pending |

## Protocol checklist

- Magic/version/type/request-id/payload length are explicit and bounded.
- Frame length matches the seqpacket record exactly.
- A credential/ancillary failure is fatal. An attributable wrong-role,
  unknown-type or oversize frame is a typed refusal, tolerated up to
  `MAX_PROTOCOL_VIOLATIONS` (8); a duplicate `ConfigureLog` is a refusal, not a
  worker exit.
- Text fields reject embedded NUL and are truncated only on encode.
- Descriptor passing is operation-specific, count-checked and rights-minimized.
- Peer UID/SID/session is checked; manual invocation cannot downgrade transport.
- Request/response ids cannot be reused to confuse a pending operation.
- One in-flight transaction per worker where the design says so.
- EOF, send failure and frame corruption that makes the stream unattributable
  poison/close the channel. An idle receive timeout must not close a Windows
  message-mode pipe.
- No generic privileged path-write or arbitrary descriptor RPC.
- Version 7 fixed router-file reads accept only file IDs 1..4, query length
  with limit 0 or transfer 1..32768 bytes, echo generation/file id, and
  return no data on `Missing`/`Rejected`. Validate leaf type/owner/link
  count/inode/size and scrub both worker and client buffers on failure.

## Lifecycle checklist

1. Prepare configuration and capabilities before spawning.
2. Spawn with no inherited handles except the explicit channel/root contract.
3. Child validates fds, closes standard descriptors, applies sandbox.
4. Child acknowledges only after sandbox and configuration succeed.
5. Parent treats failure as fatal for the requested isolation; no fallback.
6. Shutdown stops new work, drains bounded work, sends shutdown, escalates
   SIGTERM/SIGKILL as designed, reaps exactly once and closes descriptors.
7. Restart is bounded and generation-fenced; stale replies cannot authorize a
   new generation.
8. Parent death is detected by EOF/channel loss where required.

## Platform handoff

- On OpenBSD, check inherited roots and reservations before pledge.
  The on-demand broker is disabled. Active channels use `SOCK_SEQPACKET`.
  Review the separate `imsg` adapter with `openi2pd-openbsd`.
- On Linux, trace the log supervisor's AF_UNIX limit through child
  launch. Preserve the file worker's append flags and its stricter
  socket policy. Check Landlock, capabilities and pidfd availability.
- On Windows, check pipe DACLs, restricted tokens, Job Objects and actual
  AppContainer use with `openi2pd-linux-windows`.
- On Android, the UI, router and SAF broker share the application UID.
  The isolated SU3 verifier has a different trust boundary. Check
  Binder callers, mapping generations and provider revocation on device.

## Tests to prepare

- `test-privsep-protocol` / `-authorization` / `-capabilities`: codec,
  registry, role/descriptor policy.
- `test-privsep-supervisor`, `-worker-identity`, `-credentials`: restart ladder,
  hello/fd contract, credential binding.
- `test-privsep-linux-ipc` / `-linux-sandbox`: peer credentials, descriptor
  transfer, Landlock/seccomp.
- `test-privsep-openbsd-imsg` / `-openbsd-policy`: imsg framing and pledge
  policy.
- `test-privsep-windows-ipc` / `-windows-isolation` / `-windows-supervisor`:
  pipe/DACL/peer, role/capability table and restart.
- `test-datastorage-{protocol,worker,client}`, `test-router-storage`,
  `test-artifact-storage`, `test-torrent-storage-*`: storage generation,
  cancellation and worker lifecycle.
- `fuzz-privsep-protocol`, `fuzz-log-record`: codec/log parsers. A new parser
  also needs `tests/fuzz/corpus/<target>/` and the four-way fuzzer inventory.
- The state-machine tests exist; no child-process/fork restart test is claimed.

Add labels `ipc;security;platform`; platform-only tests must register only on
their host. Do not execute them locally.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: agent security architecture.
-->

# Security architecture and trust boundaries

The canonical human description is
[`docs/security/threat-model.md`](../../docs/security/threat-model.md) and
[`docs/security/privilege-separation.md`](../../docs/security/privilege-separation.md).
This page records the current defensive model used by implementation and
review agents.

## Assets and adversaries

Assets: router and destination private keys, session/ratchet keys and
nonces, router identity and anonymity sets, netDb/RouterInfo/LeaseSet and
peer state, logs and diagnostics, configuration, address books, torrent
metadata/payload, application credentials and administrative IPC.

Adversaries: remote peers and malformed wire/persisted data; a malicious
local same-UID process (inside the key trust boundary); a compromised
worker; a compromised core; a malicious local IPC client; and resource
exhaustion.

## Current boundaries

- **Router core (`i2pd`)**: legacy combined authority: external network,
  filesystem reads and persistent writes, and long-term keys. It is not
  yet the target split and may not be advertised as isolated from its own
  persistent-write capability.
- **Optional Unix workers**: typed channels isolate log writing, fixed
  router files, hash-named artifacts/private inputs, torrent payload/state,
  Linux direct SSU2/NTCP2 sockets, pre-provisioned router signing and
  signed reseed extraction. Each worker applies its own pledge/unveil,
  seccomp/Landlock/Capsicum or Windows token/AppContainer policy before
  serving frames. Disabled or unavailable backends fail closed.
- **Supervisor**: launches and restarts bounded workers; OpenBSD installs a
  protocol/exec-free policy over pre-created workers, Linux retains the
  account's filesystem read authority while restricting new sockets, and
  Windows uses protected named pipes, restricted tokens, Job Objects and
  worker supervisors.
- **Local interfaces**: Unix sockets authenticate peer UID/GID; Windows
  message-mode named pipes use protected DACLs, local-only mode, a bounded
  first-frame read before impersonation, peer SID/session/PID/integrity
  checks, a spawn nonce and read-only NUL stdio fallback for low-integrity
  workers; Android uses the application sandbox, separate declared
  processes/services and JNI/Binder checks.
- **Network privacy**: application services intended for I2P must not
  silently fall back to conventional DNS/Internet routes. Local forward
  hostnames are validated and resolved with bounded asynchronous deadlines;
  `.i2p`/`.i2p.alt` names and ambiguous numeric/hex forms are rejected before
  resolver use. HTTP/SOCKS outproxy target classification accepts only
  canonical dotted-decimal IPv4 (plus blocked IPv6 forms) and rejects
  octal/hex/shorthand numeric spellings with or without port suffixes.
- **Diagnostics and status**: ordinary logs redact full local paths to a
  validated leaf label or placeholder. TUI/CLI and Android security status
  surfaces are read-only and distinguish configuration/manifest markers from
  runtime sandbox or worker-liveness validation.

## Residual gaps

The core remains the largest privileged component and owns most network
state and keys. The target is to move remaining transport sockets, netDb
and identity persistence and signing/decryption authority into bounded
processes without changing wire formats. No source review substitutes for
platform-specific runtime validation. See
[`process-matrix.md`](process-matrix.md) and
[`pending-validations.md`](pending-validations.md).

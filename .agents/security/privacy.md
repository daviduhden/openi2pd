<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: agent privacy and metadata notes.
-->

# Privacy, metadata and diagnostics

Canonical human references:
[`docs/security/privacy.md`](../../docs/security/privacy.md),
[`docs/security/README.md`](../../docs/security/README.md) and the
`openi2pd-i2p-interop` / `openi2pd-memory-security` skills.

## Controls

- No telemetry, analytics, advertising, remote assets or automatic reports
  to third parties. Optional clients remain I2P-only; no silent DNS or
  clearnet fallback.
- Log records are bounded and pass strict UTF-8/control sanitization plus
  known-field redaction in both sender and worker. Never add secret keys,
  passwords, tokens, private keys, nonce material or full personal paths to
  ordinary logs; `LogPathLabel()` renders a validated leaf or `<path>`, and
  advanced debugging remains explicit and temporary.
- Persistent files use private directories/descriptors, atomic replacement,
  ownership/mode checks and explicit recovery. Backups, logs and diagnostics
  are sensitive and must be reviewed before sharing.
- Resolver boundaries distinguish `.i2p`/b32/b33/internal destinations from
  transport and explicitly authorized external names. Local address-book
  and I2PSnark operations must not use conventional Internet fallbacks.
- Android logging, notifications, screenshots/clipboard, backups and
  provider grants follow the same minimization rules; effective security
  and privilege status is read-only and does not expose key material.

## Known limit

A field-name filter cannot detect arbitrary secrets embedded in free-form
text; callers remain responsible for keeping them out of diagnostics.

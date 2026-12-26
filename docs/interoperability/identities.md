<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable identities.
-->

# Identities

- Identity certificates, key types and signature types follow Java
  2.14.1. RSA identity verification uses Java `SHA*withRSA` DigestInfo
  mode by default with explicit raw-digest mode only for SU3 and raw
  fixture controls.
- Destination key files contain private keys. They
  are written through atomic private helpers and never logged.
- For blinded destinations, preserve complete b33 labels. Shared
  secret/auth keys must not be truncated or exposed in diagnostics.
- Offline signing keys and LeaseSet2/encrypted LeaseSet self-verification
  are fail-closed.
- `SecureBytes` owns high-value key material where implemented. Some
  compatibility string/vector holders remain.

The identity exchange fixture signs serialized destination bytes with
Java keys for Ed25519, P-256, P-384, P-521 and RSA-2048 and verifies
both directions, including tampered negative controls.

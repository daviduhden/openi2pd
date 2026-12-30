<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: known interoperability differences.
-->

# Known differences

Intentional, documented differences (not interoperability defects):

- I2PControl password artifact uses native PBKDF2-HMAC-SHA256 record
  instead of Java bcrypt. Plaintext migration occurs only when the
  native artifact is absent.
- Address-book HTTPS subscriptions verify TLS 1.2+ and enforce bounded
  I2P-only redirects. Java 2.14.1 does not perform verified `.i2p`
  HTTPS itself.
- Native administrative control is the closed typed TUI/Android/IPC
  protocol. No web admin console or desktop JVM exists.
- Address-book conflict source labels expose only sanitized host names,
  never full subscription URLs or HTML anchors.
- Native Android application ID remains `dev.uhden.i2pd` with Java 25
  source/API-29 floor. It is not a Java Android fork.
- A router garlic clove carrying another garlic message (type 11) is
  rejected in `RouterContext::HandleCloveI2NPMessage` before allocation as
  a hardening divergence from Java 2.14.1, which queues a nested local
  garlic; the generic Java-shaped clove allow-list still includes the
  type. Valid direct garlic still propagates outer peer and session
  authority to its non-garlic cloves; tunnel-delivered garlic never gains
  netDb reply authority.

See the [application comparison](applications.md) for mailbox limitations,
[netDb](netdb.md) for cache and publication behavior, and
[I2PSnark](torrents.md) for transfer coverage.

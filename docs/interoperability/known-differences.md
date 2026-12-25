<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: known interoperability differences.
-->

# Known differences

Intentional, documented differences (not interoperability defects):

- I2PControl password artifact uses native PBKDF2-HMAC-SHA256 record
  instead of Java bcrypt; plaintext migration occurs only when the
  native artifact is absent.
- Address-book HTTPS subscriptions verify TLS 1.2+ and enforce bounded
  I2P-only redirects; Java 2.14.1 does not perform verified `.i2p`
  HTTPS itself.
- Native administrative control is the closed typed TUI/Android/IPC
  protocol; no web admin console or desktop JVM exists.
- Address-book conflict source labels expose only sanitized host names,
  never full subscription URLs or HTML anchors.
- Native Android application ID remains `dev.uhden.i2pd` with Java 25
  source/API-29 floor; it is not a Java Android fork.

Open static residual gaps are tracked by proposal IDs in
[docs/parity](../parity/README.md), including reverse blind cache
(`PROP-2005`), LeaseSet receipt separation (`PROP-2006`), Sybil
persistence (`PROP-2002`), SusiMail scope (`PROP-2010`/`PROP-2023`) and
I2PSnark durable discovery gaps.

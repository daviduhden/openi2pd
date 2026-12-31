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
- A garlic clove carrying another garlic message (type 11) is rejected
  in every clove delivery path and the generic clove allow-list excludes
  the type, as a hardening divergence from Java 2.14.1, which queues a
  nested local garlic. Valid direct garlic still propagates outer peer
  and session authority to its non-garlic cloves; tunnel-delivered garlic
  never gains netDb reply authority.
- SAM UDP-forward and BOB `inhost`/`outhost` ASCII hostname resolution is
  bounded (60 s/8 s) and fails the request closed on resolver timeout or
  failure, and refuses `.i2p`/`.i2p.alt` names before DNS; Java's
  `InetSocketAddress` may retain an unresolved endpoint at session creation.
- Torrent comment deduplication intentionally ignores timestamps (stricter
  anti-replay than Java's four-hour bucket), wire ages saturate at int32
  maximum instead of wrapping/narrowing, and `filter` is an ignored hint as
  in Java; Java's rating/name/text tie ordering vs local-id tie order remains
  a presentation difference only.

## Tracked parity and evidence gaps (not intentional differences)

- Android optional mail profiles use transient tunnel keys and session-only
  drafts, attachments and mailbox details; there is no persistent mail cache
  or Sent folder. Android optional IRC has no OTR provider, multi-network or
  background session, and NickServ/ChanServ credential commands remain
  blocked.
- Checked-in parser fixtures retain historical `i2p-2.13.0` provenance, not
  `i2p-2.14.1` target evidence. DatabaseLookup reply key `0x12` is a
  fail-closed `known_gap` because the proposal-154 derived KDF is absent, not
  a validated compatibility result. Current pending formats and mixed-role
  scenarios are listed in the [validation guide](validation.md) and
  [parity validation register](../compatibility/known-limitations.md).
- Native/Java migration of keys, configuration, metainfo and resume state is
  not automatic; backup and separately validate any migration.

See the [application comparison](applications.md) for mailbox limitations,
[netDb](netdb.md) for cache and publication behavior, and
[I2PSnark](torrents.md) for transfer coverage.

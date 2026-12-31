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
  nested local garlic. ROUTER and TUNNEL clove instructions otherwise
  follow Java's stricter targeted-clove allowlist before local or forward
  delivery. Valid direct garlic still propagates outer peer and session
  authority to its non-garlic cloves; tunnel-delivered garlic never gains
  netDb reply authority.
- HTTP proxy `proxy.i2p` helper paths return fixed local 200/409/400/404
  replies and never add address-book entries, update b32 mappings or
  mutate blinding/helper state. The proxy otherwise follows Java target
  policy: reserved local replies before lookup, single-label clearnet
  refusal before resolution, 502/504/400 missing-b32 classification,
  503 when no outproxy is available, and removal of `Set-Cookie`
  supercookies scoped to `i2p`, `b32.i2p`, `i2p.alt` or `b32.i2p.alt`.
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
  `i2p-2.14.1` target evidence. DatabaseLookup reply key `0x12` is
  structurally parsed as a parse-only 32-byte public key, but the native
  implementation fails closed with no encrypted response because the
  proposal-154 derived KDF is absent; this remains a `known_gap`, not a
  validated compatibility result. RouterInfo embedded-IPv4/multi-address
  selection, targeted-clove forwarding, three-referral cap, 512-exclusion
  bound and ordinary-router cached RouterInfo replies are static source
  adaptations pending mixed validation. Current pending formats and
  mixed-role scenarios are listed in the [validation guide](validation.md)
  and [parity validation register](../compatibility/known-limitations.md).
- Native/Java migration of keys, configuration, metainfo and resume state is
  not automatic. Java tunnel section fields and `option.*` spellings are
  normalized fail-closed by the parser (`delayOpen` only for TCP/IRC client
  destinations, unsupported `useSSL=true`/proxy `delayOpen=true` rejected,
  DCC opt-in inert, residual unmapped options inert), but this is static
  parser support only; back up and separately validate any migration.

See the [application comparison](applications.md) for mailbox limitations,
[netDb](netdb.md) for cache and publication behavior, and
[I2PSnark](torrents.md) for transfer coverage.

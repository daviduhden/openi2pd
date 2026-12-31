<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: network privacy.

Documents network privacy boundaries.

-->

# Network privacy and name resolution

openi2pd keeps I2P routing separate from conventional Internet access.
That separation is a design contract, not a claim that a compromised
application or host cannot leak data.

## Boundaries

- Router transports connect only to routers from the netDb and
  configured reseed sources. No telemetry, analytics, advertising or
  automatic external diagnostics are present.
- Local destination and service names (`.i2p`, `.b32.i2p`, `.b33.i2p`
  and address-book aliases) resolve through I2P naming and destination
  lookups, never through the host DNS resolver. An unresolved destination
  fails explicitly instead of falling back to clearnet DNS.
- Local application listeners and workers use loopback or anonymous Unix
  IPC. Administrative listeners are local by default and use bounded typed
  operations; they are not a web console.
- Optional mail, IRC and I2PSnark clients operate over configured I2P
  routes. Clearnet tracker fallback, direct BitTorrent peers, external
  WebViews and remote application assets are absent. Outproxies are never
  enabled automatically.
- Local hostname operands accepted by SAM/BOB forward endpoints and
  similar adapters are limited to bounded ASCII hostnames and resolved
  asynchronously with deadlines. I2P names and ambiguous numeric/hex forms
  are rejected before a resolver is armed. HTTP/SOCKS clearnet target
  classification accepts only canonical four-part decimal IPv4 literals and
  canonical IPv6 literals (including canonical embedded IPv4 suffix forms);
  octal (`0177.0.0.1`), hexadecimal (`0x7f.0.0.1`/`0x7f000001`), shorthand
  and mixed numeric spellings are refused with or without a valid numeric
  port before resolution. IPv6 forms whose embedded IPv4 is blocked/private/
  loopback (for example canonical `::ffff:127.0.0.1` or `2002:7f00:0001::`)
  and noncanonical embedded IPv4 spellings (`::ffff:0177.0.0.1`,
  `::ffff:127.1`) are also refused; canonical public embedded IPv4 forms
  remain accepted. Zone identifiers and malformed bracket/port authorities
  fail closed.
- Ordinary diagnostic logs use validated leaf labels or fixed markers
  instead of full local paths, keeping account names, directory trees and
  private file paths out of log records.
- TLS-capable services validate certificates and use maintained OpenSSL,
  LibreSSL or platform trust providers; a subscription or provider failure
  fails closed rather than downgrading transport security.

## What remains outside the boundary

The host operating system, a same-UID process, the chosen external
reseed/subscription operator, configured outproxy, and the applications
themselves can still observe or disclose information. A browser's own
cookies, accounts and fingerprints are outside the router's control. See
[limitations](limitations.md) and [privacy](privacy.md).

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Known limitations

This page collects the main deliberate limitations and open gaps. It is a
summary; each section links to the authoritative detail.

## Security and process isolation

- The router core still combines network access with persistent writes for
  router files, netDb data, profiles and destination keys. Delegated storage
  workers, logging supervisors, direct network workers and reseed verification
  reduce specific authorities only when enabled and supported by the platform.
  See [process capabilities](../security/process-capabilities.md) and the
  [privilege-separation limits](../security/privilege-separation.md).
- Mandatory isolation setup fails closed rather than falling back to
  unrestricted access. An unavailable worker operation refuses the request.
  See [IPC protocol](../security/ipc-protocol.md).
- Windows OpenPGP runs GPGME in the standalone mail process rather than a
  separate helper process. Android optional mail and IRC have no native
  OpenPGP or OTR provider.
- Android application processes that share the app UID also share its storage
  and network permission; process boundaries alone do not isolate them. The
  reseed verifier and IRC session use separate UIDs when available. See
  [Android process capabilities](../security/process-capabilities.md#android).
- AppArmor profiles and some SELinux enforcement paths require host
  configuration and runtime validation; a successful build or profile install
  does not establish enforcement.

## Administration and application model

- Native administration is the closed terminal/Android/IPC surface. There is
  no web administration console, browser dependency or desktop JVM runtime.
- The native GUI-free desktop clients use UTF-8 consoles on Unix and a Win32
  console backend on Windows. Optional clients do not link the router
  archives.
- Android uses application ID `dev.uhden.i2pd` and Java namespace
  `dev.uhden.i2pd.router`. Changing the displayed name does not change them,
  and in-place updates require signing continuity.
- Java console plugins and Java-only APIs are not available in the native
  router or Android app.

## Protocol and feature limits

- SAM supports versions 3.0 through 3.3. Legacy SAM 1 and 2 are outside the
  native range.
- BOB remains a legacy compatibility bridge; new clients should prefer SAM.
  Its `i2pd` extensions and command subset are documented in
  [i2pd-specifics](../devs/i2pd-specifics.md).
- Intentional differences from Java `2.14.1` include the
  PBKDF2-HMAC-SHA256 I2PControl credential format, stricter TLS and redirect
  validation for address-book subscriptions, rejection of nested garlic
  cloves, fixed non-mutating HTTP proxy `proxy.i2p` helper replies, bounded
  hostname resolution for SAM UDP/BOB, and stricter torrent comment
  deduplication and age saturation. The full list is in
  [known differences](../interoperability/known-differences.md).
- DatabaseLookup reply key `0x12` is structurally parsed as a parse-only
  32-byte public key, but the native implementation refuses an encrypted
  response and never falls back to cleartext because the proposal-154
  derived KDF is absent; Java accepts that wire form. This is a documented
  gap, not a compatibility pass.
- Targeted ROUTER/TUNNEL clove filtering and forwarding, three-referral
  search replies, the 512-hash `DatabaseLookup` exclusion bound,
  ordinary-router cached RouterInfo replies, and RouterInfo multi-address
  or embedded-IPv4/Yggdrasil SSU2 selection are static source adaptations
  only; mixed validation against Java 2.14.1 remains pending.
- Java 2.14.1 `tunnels.conf` field and `option.*` aliases are normalized
  statically, with fail-closed rejection of conflicting aliases, malformed
  mapped switches, unsupported `delayOpen=true` types and proxy/other
  `useSSL=true` types without listener TLS. `delayOpen` uses the deferred
  exclusive private client lifecycle only for TCP/IRC client destinations,
  DCC opt-in remains consumed while DCC/XDCC is always refused, and residual
  unmapped options stay inert. Mixed native/Java configuration migration and
  runtime behavior remain pending validation.
- MetaLeaseSet, Datagram2/Datagram3, SAM 3.3 session/subsession flows, DSRM
  sender binding, tunnel-build time windows and I2CP HostLookup/BlindingInfo
  variants have static or prepared coverage only. See
  [interoperability](interoperability.md).
- There is no automatic migration of destination keys, configuration,
  metainfo or torrent resume state between native and Java profiles. Back up
  private files and validate any migration separately.

## Optional clients

- Android mail uses transient tunnel keys and keeps drafts, attachments and
  mailbox details in session memory; it has no persistent mail cache or Sent
  folder. Android IRC has no OTR provider, multi-network support or background
  session, and credential commands remain blocked.
- Desktop mail and IRC are optional build targets (`I2PD_BUILD_MAIL`,
  `I2PD_BUILD_IRC`) and are disabled by default. OTR and OpenPGP providers are
  separate options; without them protected sends are unavailable with no
  plaintext fallback.
- Optional Windows mail/IRC clients and Windows OpenPGP are statically
  reviewed; manual Windows compilation and runtime validation remain
  pending.

## Pending mixed-role and migration scenarios

These scenarios have static or prepared fixtures only; the 4.3.0 mixed
router/tunnel-proxy runs do not cover them, no device result is recorded, and
none is a compatibility pass:

- NTCP2 and SSU2 role swap, loss/reordering, proxy and relay paths, and
  tunnel replacement or delivery acknowledgment under mixed hops.
- Floodfill and LeaseSet behavior with Java peers, including encrypted and
  blinded lookups, MetaLeaseSet (type 7), sender-bound DSRM authority and
  tunnel-build time windows.
- SAM 3.3 and stream/datagram flows (`ADD`/`REMOVE`, `FORWARD`/`ACCEPT`/`RAW`,
  Datagram2/3), I2CP HostLookup/BlindingInfo variants and proxy refusal paths.
- Android device mixed-peer, SAF recovery, revoked-provider and locale cases.
- Native/Java migration of keys, configuration, metainfo and resume state.
  Java tunnel section field/option alias normalization is static parser
  support only; there is no automatic key/config/metainfo/resume conversion
  and no silent key rotation. Back up private files and validate any
  migration separately.

## Validation and release caveats

- The checked-in parser fixtures are historical `i2p-2.13.0` corpus data, not
  `i2p-2.14.1` target evidence. The 4.3.0 release recorded mixed-router and
  tightened tunnel/proxy exchanges on `089cd1795`, but has no differential
  parser run or device validation for every prepared scenario.
- Release evidence applies only to its exact revision. Historical `4.2.0`
  evidence covers that earlier revision; 4.3.0 evidence covers
  `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`. Later source changes need their
  own exact-revision runs. See the
  [validation matrix](../maintainers/continuous-integration.md) and
  [interoperability validation](../interoperability/validation.md).
- Experimental FreeBSD, NetBSD, macOS, ReactOS and FreeDOS paths have no
  published release packages or complete runtime evidence. See
  [supported platforms](supported-platforms.md).

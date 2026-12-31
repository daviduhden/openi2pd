---
name: openi2pd-i2p-interop
description: Use when checking or changing I2P wire behavior against the pinned I2P Java 2.14.1 target, including NTCP2, SSU2, I2NP, netDb, RouterInfo, LeaseSet, SAM, I2CP, Streaming and Datagram parity.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd I2P interoperability

For private LeaseSets, compare the authority that admitted the answer
with the current I2CP registration at the point of use. Test retained
streams and datagrams after a same-kind credential replacement. Fresh
authorization can reopen an identical signed publication. It cannot
grant a different session the original credential. Review
`CheckGrantLifetime`, `TestBlindedCredentialRotation` and
`OpenPrivateReply` alongside the live consumers. Test both caller
directions separately from local cache and source guards.

Trace UDP source, relay, application and destination ports independently.
The TCP peer controls SOCKS association source admission. A protocol-
specific listener must respect both halves of a tunnel reservation. Keep
the blinded record through deferred SAM handoff. For queued datagrams,
check revocation after wrapping, before the tunnel call. A true local
send result only reports queue admission. For I2CP, follow both executor
paths and check the same cache entry and request generation before commit.

Trace each referral through delayed delivery, duplicate requests and
tunnel withdrawal. Keep the narrowest direct-route permission. Compare
the request envelope selected for the floodfill separately from the
reply-key flag. A SOCKS association cannot prove SSU2 peer interoperability.

## Activate when

Use this skill for protocol serialization, framing, negotiation, timestamps,
signature scope, replay rules or client behavior that must match I2P Java.
Combine it with the transport/client implementation skill and with
`openi2pd-cryptography` when keys, signatures or ratchets are involved.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. The current comparison
target is
I2P Java `i2p-2.14.1`, peeled commit
`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` (tag object
`1e85daffd1d5ab4add91a0fc7af30525dcca2808`), verified from the official
remote tag refs. It is external and read-only. Existing audit matrices use
historical 2.13.0 evidence and are pending a 2.14.1 source re-audit; do not
relabel old findings, fixtures or runs as 2.14.1 evidence.

## Inspect first

- Read the [detailed parity register](../../audits/feature-parity/FEATURE-PARITY.md) and
  [exchange evidence](../../audits/interoperability/INTEROPERABILITY.md) for task IDs and
  historical findings. Keep the public pages focused on observed behavior,
  version pins, gaps and client requirements.

- The exact C++ parser/serializer and all of its call sites.
- The matching Java class/function in the read-only reference checkout, if it
  is available to the coordinator.
- [`../../../.agents/audits/interoperability/INTEROPERABILITY.md`](../../../.agents/audits/interoperability/INTEROPERABILITY.md) and
  [`../../../.agents/audits/feature-parity/FEATURE-PARITY.md`](../../../.agents/audits/feature-parity/FEATURE-PARITY.md), including
  residual gaps.
- Deterministic fixtures in `tests/interop/` and their provenance notes.
- The relevant protocol document in
  [`../../../docs/protocols/README.md`](../../../docs/protocols/README.md).

## Reference sources

- [`../../audits/interoperability/INTEROPERABILITY.md`](../../audits/interoperability/INTEROPERABILITY.md) —
  Java class/function references, confirmed findings and open work.
- [`../../../.agents/audits/feature-parity/FEATURE-PARITY.md`](../../../.agents/audits/feature-parity/FEATURE-PARITY.md) —
  functional matrices for router, crypto, client services, torrents and
  administration.
- [`../../../tests/interop/README.md`](../../../tests/interop/README.md) and
  [`../../../tests/interop/FIXTURES.md`](../../../tests/interop/FIXTURES.md) —
  harness and fixture rules.
- [`references/wire-review.md`](references/wire-review.md) — protocol matrix
  and differential-test checklist.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. the Java source path, tag/commit and relevant method;
2. the C++ parser/serializer, error behavior and callers;
3. a byte-level difference list;
4. existing valid/malformed fixtures and missing cases.

Never vendor Java source, copy GPL implementation text, contact a public I2P
peer or add a hidden external checkout. The reference is for reading only.

## Parallel implementation

- Split by independent protocol/message family. Do not edit the same parser,
  serializer or shared header from two workstreams.
- One owner updates the compatibility matrix per finding; do not let multiple
  agents append conflicting rows. Shared parser/serializer headers,
  `tests/interop/` fixtures and matrix rows require coordinator review.
- Keep the C++ implementation independent. Do not translate Java source
  wholesale; implement from the specification and observed behavior.
- Protocol changes that alter a wire format require a specification reference,
  compatibility rationale and regression before merge.

## Conventions

- Apply the [source documentation policy](../../../AGENTS.md#source-documentation-policy)
  to wire comments; cite the relevant specification and distinguish static
  interpretation from tested interoperability.

- Preserve exact byte layout, field order, endianness and signature scope.
- Reject malformed/truncated input before state mutation or allocation.
- Preserve unknown-field handling and version negotiation deliberately; do not
  silently accept an unsupported version.
- Distinguish “Java-compatible by static comparison” from “dynamically
  interoperable”. The latter requires a controlled peer run.
- Keep test vectors deterministic and provenance-documented; never use live
  network captures as the only evidence.
- Do not copy Java architecture, threading or accidental behavior unless a
  protocol requirement justifies it.

## Known issues and decisions

Publish Java destination addresses before starting a one-hop server
that needs the native peer. Keep final tunnel readiness separate.
Size exploratory pools as well as service tunnels for the isolated
two-router topology. Check transit admission before increasing waits.
Keep the native and Java client passes in separate disposable trees.
Require three transfers and six refusal probes per client implementation.
For Java 2.14.1 Streaming use type-0 destination encryption keys with
type-4 LeaseSet2 encryption. Check both pins independently.
Keep Java reply LeaseSet bundling enabled for unpublished clients.
A received SYN alone does not establish a return route.
Inspect the network namespace, privilege drop and exact proxy refusal
codes in both mixed jobs before accepting a negative result.

- DatabaseLookup bit 0 requires a nonzero TunnelId. DatabaseStore
  with a reply token encodes zero for an intentional direct route.
  Test the absent route and a supplied invalid tunnel separately.
  Include the two-byte offset and I2NP header in capacity checks.
For NTCP2 Options, seed a nondefault policy before testing short or
absent blocks. Compare pointer and span failure outputs separately.

- I2PTunnel/proxy interoperability is separate from I2CP route tests. Use
  `tests/interop/tunnel-proxy-exchange.sh` with `I2PTunnelExchange.java` and
  `proxy-service-probe.pl` for the prepared loopback matrix: native HTTP
  proxy/SOCKS/client tunnel -> Java HTTP/TCP services and Java HTTP proxy/
  SOCKS/client tunnel -> native services, plus negative loopback/clearnet
  refusal controls. Both routers use private netid 42, seeded RouterInfo
  files, native address-book persistence/subscriptions and
  reseed/outproxies/SAM/BOB/TUI/I2PControl disabled (Java uses empty
  hosts/clients config without subscriptions or console), and temporary
  0700/0600 keys; `.b32.i2p` targets avoid public DNS. Negative controls cover
  loopback, private `10.0.0.1` and documentation clearnet `192.0.2.1` with no
  configured outproxy. Keep raw router and client logs out of stderr
  and artifacts. Require the exact reply bytes and EOF. Java 2.14.1
  requires ElGamal destination certificates for session creation while
  `option.i2cp.leaseSetEncType=4` restricts LeaseSet2 to ECIES X25519;
  Java `startHttpClient()` does not pass a private key file to
  `runHttpClient()`, so the Java HTTP proxy identity is transient and the
  helper leaves `persistentClientKey` unset for that tunnel.
  The matrix is prepared, not dynamically validated; inspect the manual
  `tunnel-proxy-interop` job and its isolation pins before claiming evidence.

- Java 2.14.1 tunnel configuration import is normalized before construction:
  `interface`/`listenPort`/`targetHost`/`targetPort`/`targetDestination`/
  `spoofedHost`/`privKeyFile`/`sharedClient`/`proxyList`/`outproxyType`/
  `proxyAuth`/`proxyUsername`/`proxyPassword`/`ipmapping.*` and
  `option.i2cp.*`/`option.i2p.*`/`option.inbound.*`/`option.outbound.*`/
  `option.crypto.*`/`option.latency.*` (including `leaseSetOption.*` and
  `leaseSetClient.*`), exact Java post/HTTP/keepalive options,
  `option.i2cp.destination.sigType` -> `signaturetype`,
  `option.targetForPort.*`/`option.spoofedHost.*`, `option.useSSL`, and
  `option.i2cp.delayOpen` map to flat native keys. Equal aliases collapse;
  conflicting aliases or direct duplicates and malformed mapped booleans/
  signature types reject the parse without echoing values. `delayOpen=true`
  is accepted only for TCP/IRC client destinations with the deferred
  exclusive-private pool/keepalive lifecycle and fails closed for proxies,
  UDP and Streamr; `useSSL=true` maps to `listentls` or `ssl` but fails closed
  for proxies/other types lacking listener TLS; DCC opt-in is consumed while
  native IRC filters still refuse DCC/XDCC; residual unmapped options stay
  inert. Regression: `test-tunnel-config-input`, `test-i2ptunnel-targets`,
  `test-i2ptunnel-stop`. Static only; mixed native/Java configuration
  migration remains pending.

- Compare I2CP BandwidthLimits fields 3 and 5 under asymmetric
  transport snapshots. Equal startup credits can conceal reuse of
  the larger credit for both directions. Check absent and explicit
  zero burst values before transport startup clamps the raw option.

- Keep I2CP server snapshots read-only. Session handlers pin a mutable
  destination under the same mutex and release the lock before use.
  Capture HostLookup option flags by value because the request borrows
  the receive buffer. Check SAM overrides on every session variant.

- For delegated NTCP2, trace both session admission paths through
  `NTCP2Stream` and the Linux relay in `privsep/Stream.cpp`. Match the
  IPC generation and request independently of the connection attempt.
  An exchange can deliver another pending attempt or an inbound stream.
  Preserve the peer check and original timer even when a session arrives
  after cancellation. Recheck that anonymous local sockets are bound to
  the worker PID and credentials before giving Asio ownership, and that
  only direct TCP receives TCP-specific socket options. Pair the real
  relay fixture in `test-privsep-worker-identity` with the separate TCP
  and UDP denial probes in `test-privsep-linux-sandbox`. Neither fixture
  establishes live Java handshake interoperability.

For encrypted LeaseSet grants trace `ACCESS-PREPARE` from the local
connection through the admin queue to `LeaseAccess::Consume` before
the private read. A queue ticket stays daemon-only and cannot revoke
a key. Exercise failed input, replay, foreign owners, stale store
hashes and an already admitted decrypt across revocation. Check the
Windows owner and protected DACL on the read handle. Android instead
checks the picker permit a second time under the daemon epoch lock.
Keep the binary input and 32-byte key out of all presentation paths.

Address-book cursors depend on both membership and provenance.
Interleave a subscription update between pages even when the last
key survives. Retry a read once from zero only for the exact stale
marker. Never retry a mutation or a malformed page. A scan of 256
names can end on a skipped origin, so validate that key against the
same revision without requiring it to match the origin filter.
Private searches also depend on changes to public shadowing.

Compare the public ZIP filter in `libi2pd/ReseedExport.h` with
`tools/reseed.hpp` and Java's ReseedBundler. For UI export require
50 signed, recent, resident RouterInfos within 63 KiB including ZIP
overhead. Exercise self, duplicate, private and corrupt exclusions.
Check the disclosure confirmation and temporary SAF grant separately.
Keep paths and URIs out of JNI. The unsigned archive must never enter
the signed SU3 inbox.

Reseed cancellation has two separate admissions. The SAF reader consumes
its read ticket on cancellation or JNI handoff. The native job issues a
new handle and revokes it at first batch delivery. Re-query after a lost
race, never apply a stale read ticket to the running native worker. Check
that shutdown fences the entire delivery pass and that cancelled verifier
channels fail closed. Store policy can still skip individual records.

Review `NETDB-PAGE` identity filters against Java NetDbRenderer's
signature and encryption predicates. Use the RouterIdentity types,
independent of advertised transport versions. Keep the 8192-entry
sample and 200-row page ceilings and bind cursors to the same run,
directory, filter and membership. Verify that changing the capability
invalidates even an empty page. Android projects numeric rows only,
without hashes, addresses, timestamps or profile histories.

For diversity comparisons, keep the 20-observation floor per decile
and require three distinct sampling slots per five-minute window.
Repeat status reads must not manufacture evidence. Compare only adjacent
windows of the same router run, retain no group keys, and keep warnings
out of routing decisions. Zero denotes insufficient data even when the
other two categories have a valid trend.

- Runtime pool templates cover registered client destinations.
  Keep the view and apply tickets distinct, expire both and bind
  the reviewed shape to the registry owner, pool and generation.
  Test hash replacement and a stop/start cycle even if the same
  shape returns. Draw length and variance from one locked copy.
  Admin templates reject zero hops and invalid extrema. I2CP
  retains its existing clamping and zero-hop semantics. Edits
  affect future builds, leaving live and pending paths intact.

- Selection counters represent predicate evaluations, including
  retries. Preserve short-circuit order, the exact random draws and
  the distinction between absent profiles and actual rejections.
  Inspecting counters must not invoke IsBad, load profiles, record
  router hashes or refresh cache residency. Exercise an absent
  profile before and after a runtime ban in the reuse fixture.
  Keep the three eight-counter rows aligned with the translated
  labels and Android snapshot indices 19 through 21. Check the
  last row after a codec round trip and reject short rows.

- For reachability, separate the age of an attempted PeerTest
  from the completed observation. Require msg 7 from the Charlie
  learned via signed msg 4. Invalidate results on offline/online
  transitions and restart. A recent UPnP result only qualifies
  IPv4 filtering. It can cover TCP and cannot prove UDP access.
  Treat expired or contradictory observations as unknown.

- Compare transport dispatch and router.info storage at the same
  boundaries. Count waiting when an attempt starts and execution
  when it returns or throws. Exclude stale batches and coalesced
  snapshots. A retained retry keeps the original enqueue time.
  Percentiles are bucket ceilings across six monotonic minute
  slots, including the current minute. A missing sample differs
  from a zero-duration sample. Neither histogram measures network
  RTT or identifies a peer, destination or storage path.

After an SSU2 close, keep the next send nonce under exactly one
owner. Verify the pinned endpoint, complete short-header AEAD,
packet number and block framing before a late reply. Never route
these packets through ordinary data dispatch. Test the lost final
ACK with a capture transport in `test-ssu2-control-plane`. Check
that a reused pending or admitted ID retires the old keys, a final
reason-1 ACK receives no reply, and expiry and Stop wipe the cache.

For client tunnel preferences, compare at most two random candidates
using resident profiles. Keep a quarter of draws unranked and leave
exploratory pools unrestricted by tiers. Evaluate admission, peer
ordering, bans and path diversity independently. Sample inbound
checksum-checked cells before skipping tests of busy tunnels. Offered
outbound bytes do not prove delivery. Rate and latency are shared
path observations, never per-hop proof or persistent profile data.
Exercise epoch freeze and expiry in `test-tunnelpool-reuse-policy`
and bad checksums in `test-tunnel-endpoint-fragments`.

For transport bids, enforce route and address policy before scoring.
Use the first queued message even when the initial send precedes the
delayed queue. Quote bounded usage snapshots, never iterate another
executor's session map. A pending SSU2 endpoint requires matching
identity. Keep rejected bids out of the attempted prefix consumed by
peer success accounting. Pin proxy, hybrid, family and full-capacity
cases in `test-transport-connector`, including equal-cost ordering.

For long-downtime reseed, consume only the previous verified local
RouterInfo timestamp before rebuilding it. Keep the 60-day wall-clock
threshold separate from the 60-to-120-second monotonic opportunity.
The ordinary bootstrap path takes precedence. Exercise progress,
clock consensus, operator restrictions and cancellation with the
injected fetcher in `test-reseed-lifecycle`. No additional activity
history or direct transport is needed.

For initial RouterInfo publication, separate an acknowledged store
from a signed reply seen on the requested exploratory inbound tunnel.
The self-store exception only feeds the outstanding receipt and must
never update netDb. A DatabaseStore cannot authenticate the answering
floodfill. Exclude the receiver and self from verifier selection and
exclude the verifier too on the single redundant store. Pin malformed
signatures, stale timestamps, wrong tunnels and revoked attempts in
`test-netdb-persistence` and `test-routercontext-service-lifecycle`.

- Compare `NegativeLookupCache` with the router request executor,
  separately from destination LeaseSet lookups. Coalesce only active
  registrations. Count remote exhaustion once per search, never per
  attempt, local drop, failed dispatch or shutdown. Keep a fixed
  steady-clock window even on hits. A validated current RI clears
  the miss history even when no request is pending.

- For automatic floodfill promotion, distinguish recent clock
  evidence from a zero correction. Inspect both slew endpoints
  and the age of accepted consensus. Only validated outbound
  SSU2 SessionCreated timestamps confirmed by authenticated data
  count as passive votes. Retry, repeated identities and local
  adjustments cannot establish consensus. Sample transit counter
  increases per run. Sparse demand alone must not demote a node.
  Keep the signed RouterInfo transition and manual role separate.

- Separate `ExpireRoutersJob` pressure retirement from admission
  and mandatory expiry. Recompute the excess after mandatory
  removals. Check both daily neighborhoods near rollover and
  preserve the native seven-bit range. Before dropping a cached
  descriptor, verify ownership in the map and check for a live
  replacement again in the single-flight persistence job. Never
  mark a reachable peer failed just to reduce cache size.

- Compare `RefreshRoutersJob` at pass boundaries. Keep the first
  eligible refresh after restart, then check the live floodfill
  index before copying the router map. Count only selectable,
  unbanned nonlocal floodfills without loading profiles. Bound
  Java's 1500 target by half the native admission cap. A skipped
  pass does not suppress directed requests or interrupt a cursor.

- Compare NTCP2 idle sweeps with Java `EventPumper.run` separately
  from handshake and frame deadlines. Use the identity map after
  replacement, require sustained occupancy and keep jitter stable
  for each session. Preserve shorter publication and congestion
  caps. Check sends, receives, pending closes and AEAD drains in
  `test-ntcp2-handshake-bounds` before changing the pressure bands.

- For managed TCP clients and proxies, trace the v4 idle suffix from
  `libi2pd/ManagedIdlePolicy.h` through both editors and the reload
  digest. Convert seconds to literal I2CP millisecond fields once.
  Compare the two thresholds with Java's `SessionIdleTimer` and check
  `test-i2p-service-readiness` for sharing and identity preservation.
  A listener swap temporarily holds two destination references. Keep
  the managed timer armed while refusing shared demand transitions.
  Use the live pool demand for the ninth client inventory field.
  Keep HTTP server counters and v3 server records independent.

- For managed v3 server profiles, keep the six-field suffix in
  `libi2pd/ManagedServerPolicy.h` aligned with both editors. Trace
  `ManagedTunnel::ServerOptions` into the literal dotted property
  tree keys and the HTTP policy. Compare the LS2 mapping with
  `RequestLeaseSetMessageHandler`. Exercise the ten-record boundary,
  default non-HTTP quotas, v3 downgrade rejection and restart in
  `test-i2ptunnel-targets`. A changed publication on a reused identity
  must fail before service replacement.

- For managed tunnel retirement, compare Java's confirmed deletion
  with the native `retired-v1` marker. Exercise both sides of atomic
  replacement in `test-i2ptunnel-targets`, with and without a working
  storage reader. Only the exact prior revision may stay active on
  lost acknowledgment. Fence edits and reload until a fresh start,
  reopen the real directory and compare the retained public identity.
  Never retry a write to resolve an uncertain outcome.

- Check live Java lag gates in `BuildHandler` and `StartExplorersJob`.
  The old `RouterThrottleImpl` checks are commented out or deprecated.
  Native admission uses each FIFO's oldest timestamp, with a recovery
  hold. Keep the DatabaseStore reserve and local build replies outside
  optional admission. Pair predicate waits with a synchronized stop
  notification. Test both a prequeued item and a stopped queue with
  work still present. Drive pressure and recovery with a fake clock.

- Treat a DSRM peer list as hints for one router lookup. Check the
  registration visible at ingress, the queried sender and its first
  response independently. A late reply can improve the shortlist but
  cannot consume another attempt. Reapply the live floodfill index,
  XOR proximity, bans and subnet policy at selection. Bound auxiliary
  RI discovery and prevent recursion or new direct connections from
  hints. Review `IterativeSearchJob.newPeerToTry` against both
  `test-netdb-dsrm-correlation` and `test-netdb-router-admission`.
  Wire-only DSRM fixtures can serialize from the local RouterInfo,
  but referral processing also needs the LocalDestination identity.
  Assert both before reading either hash. Withdraw the latter between
  enqueue and dispatch and verify that rejection spends neither a
  reply nor an attempt. Restore it and reuse the same sender.

- Check I2NP framing at the consumer of a complete wire header.
  Java 2.14.1 uses the ordinary reader for tunnel build messages,
  the fast reader for DatabaseLookup and other common types, and
  deferred checksum verification in `UnknownI2NPMessage.convert`.
  Preserve that distinction for zero-hop inbound and opaque outbound
  tunneling. A reconstructed NTCP2/SSU2 header has no wire checksum.
  Pin the modes separately in `tests/test-i2np-dispatch-policy.cpp`.

- For transit builds, snapshot the authenticated neighbor before the
  NTCP2/SSU2 handoff. Charge the short and variable requests together
  only after separating our own pending replies. Never infer the
  previous hop from a clove. Keep the 110-second request window apart
  from active hop counts. Java uses shorter rolling participation
  buckets. Native reservations cover the entire installed lifetime,
  excluding the IBGW sender and OBEP reply gateway. Exercise duplicate
  registration and expiration with retained admin snapshots in
  `tests/test-transit-tunnel-build-replay.cpp`.

- Compare LeaseSet DatabaseStore receipts with Java `StoreJob.sendStore`.
  Zero omits the reply tunnel and one is a real token. Keep retries and
  verification outside the pending receipt phase. Fence both queued drops
  and successful timer completions by attempt identity across restart.
  Exercise null store and wrapper returns independently, preserve the
  no-cleartext boundary, and allow for inline failure or silent cancellation
  of the verification lookup. A replacement LeaseSet owns its own schedule.
  See `tests/test-destination-leaseset-session.cpp`.

Compare the product triple with the signed router.version property
independently. Exercise fresh and cached descriptors using the protocol
constant. A new marketing version or Java reference does not authorize
a new advertised network capability.

- Inspect both Linux interop matrix jobs and their distinct
  `interop-openssl-3-verdicts` and `interop-openssl-4-verdicts`.
  Check the selected formula, CMake major assertion and named JUnit
  cases independently. A passing exchange on one provider does not
  validate a different provider or the production socket path.

- For typed encryption keys compare Destination.readBytes(InputStream)
  and writeBytes(OutputStream) separately from the array writer.
  Require a matching stream and signature even if the pinned array
  copy reports a source extent mismatch. Revisit the precise location
  on reference upgrades. Never adapt the native layout to an exception.

- For SU3 ECDSA and DSA-SHA1, follow the current Java checkout's
  `SU3File.write` and `verifyAndMigrate` with a fresh reader for each
  file. Exercise P-256, P-384, P-521 and DSA-SHA1 (1024-bit cert) in
  separate ephemeral trust roots. Compare the extracted marker
  byte-for-byte before withholding it from netDb. Count native
  extraction callbacks on altered content, signature and same-CN
  wrong-curve anchors. A ZIP failure alone cannot demonstrate signature
  enforcement. DSA-SHA1 hashes the header plus content with SHA-1,
  accepts a 40-byte raw `r||s` signature converted to canonical DER,
  verifies the precomputed digest with `EVP_PKEY_verify` and the SHA-1
  signature MD, and fails closed if the provider refuses DSA/SHA-1;
  keep RSA raw PKCS#1 and Ed25519/RedDSA digest verification intact.
  `test-reseed-zip-bounds` pins native acceptance, mutation, wrong-key
  and double-hash controls. The test drives `ExtractSigned` in process
  and supplies no evidence about the verifier worker's confinement.
  Separate certificate provisioning failures from SU3 results. Keep
  PKCS#8 confined to memory and the anonymous issuer pipe. Check the
  certificate key and self-signature explicitly against the JCA pair.
  Java 2.14.1 `CertUtil.loadCert` can merely warn on a bad signature.

- For age summaries use `NetDb::GetLeaseMetadata` under the table lock.
  LS1 lacks a publication time. Keep that bucket separate from expired
  entries and never derive age by subtracting a lifetime from expiry.

- Charge transport bytes at dispatch, including each retransmission,
  before SOCKS encapsulation. NTCP2 must hold the encrypted frame and
  its owners across pacing waits, preserve FIFO and the AEAD drain,
  and close on exhausted wait authority. SSU2 admission is lossy.
  Check the split burst, abandoned tickets and stale generations in
  `test-transports-prestart-send` when changing the directional budget.
  Keep the initial 64-byte NTCP2 wait inside its original deadline.
  Subsequent handshake transfers enter the socket executor before
  using the budget timer. The rejection drain has its own timing policy.

- SSU2 data-phase MTU sampling uses original packets from the current
  validated path only. Freeze sampling during a challenge. Reset the
  packet-number boundary on migration, retain the previous controller
  on failure and never re-split an outstanding fragment. A retry can
  use the path ceiling only with its original payload and length.
  Count retransmissions before merging their map back into the session.

- Clock observations have different origins. NTP measures against
  system time, SSU2 measures against applied router time, and explicit
  deltas accumulate against the target. Seal initial steps before
  starting transports. Keep UTC boundaries on corrected milliseconds
  and deadlines on steady time. In `test-timestamp-offset`, vary wall
  and steady ticks independently and include suspend and rollover.

- Exercise local reseed through `RequestLocalReseed` separately from
  configured file bootstrap. A malformed document never invokes the fetch
  hook. Keep a correctly signed but truncated ZIP control alongside stale
  and bad-signature cases in `test-su3-bounds`. In
  `test-reseed-outdated-bundle`, a valid record followed by truncation
  must leave the entire candidate batch unpublished.
- Bootstrap and administrative reseed share one joinable worker.
  `GetBootstrapPhase` controls initial tunnel construction, exploration
  and refresh only. A degraded attempt permits discovery. Never let
  ordinary traffic bypass the RouterInfo hard cap during a download.
  Only `ImportReseedRouter` can admit a bounded import above capacity,
  and a replay does not count as progress. Exercise stop during an
  observed fetch in `test-reseed-lifecycle` and preserve the original
  cache on source failure.

- `floodfillauto` is separate consent and never overrides manual
  participation. Keep the monitor on the netDb thread with nonblocking
  lifecycle admission. Sign the role before changing the effective flag
  and release the RouterInfo lock before updating map and DHT indexes.
  Test cooldown separately from unsafe conditions, which override it.
  The bounded native DHT uses 100/200 entry/exit thresholds. Java's
  large-network thresholds would permanently favor promotion here.

- Floodfill correction is opt-in. Never infer the requester from a
  reply hash alone. Only direct transport ingress can attach a weak
  session to the original message. Verify membership at admission and
  before dispatch on the transport thread. Never use a general send
  that can reconnect to a different peer. Keep the bounded per-peer
  window and copy/expiry cases in `test-transports-prestart-send`.

- Keep adaptive admission off by default. Only token-bearing new
  RouterInfo publications enter the optional draw. Preserve the final
  map-locked hard cap, independent counters for entropy failure and
  pressure, and replacement priority after concurrent insertion.
  Exercise random-visitor filter reentry into `GetRouterUsePolicy`
  without holding the map or RNG lock.

- Keep RouterInfo storage separate from use. `RouterInfoUsePolicy`
  checks freshness at selection and reply time, while replacement
  compares against the stored generation even after expiry. Publish
  map and floodfill changes in map-before-DHT order. Refresh jobs
  recheck bounded snapshot keys on the request service and require
  exploratory tunnels. Extend `test-netdb-router-admission` with both
  a signed transport and a storage-only control for age changes.
  For `test-reseed-outdated-bundle`, compare the exact cached owners
  through friend access to `FindStoredRouter` before and after each
  import. Public `FindRouter` must still reject those expired records
  and return the fresh control.

- Count nonzero-hop builds through the two pending maps under one
  lock. Keep the owner receiving the capacity charge separate from
  the borrowed reply pool receiving the garlic tag. Rotate after
  actual admission and retain the monotonic expiry when offline.
  Exercise both reserved slots, zero-hop bypass and removed pools
  with `test-tunnelpool-build-backoff`.

- For tunnel diversity, use a single bounded set per candidate path.
  Include the trusted or connected first hop and recheck the complete
  custom path, since matched destinations can append a gateway. Cover
  nonadjacent collisions, cross-transport /24 and secondary IPv6 /56
  in `test-tunnelpool-reuse-policy`. A rejected candidate must leave
  no reservation. Compare a local RouterInfo snapshot by identity
  when applying the first-hop transport quota.

- NTCP2 data padding uses Java 2.14.1 `NTCP2Options.merge` and
  `NTCPConnection.getPaddingSize`. Recompute each complete offer from
  local sixteenths with the directions crossed. A short update leaves
  the last policy intact. Reserve the MAC and block header before
  computing the range, including the optional SessionConfirmed offer.
  Keep the receive ratio advisory and dummy traffic and delay disabled.
  Compare the wire bytes and limited room cases in
  `test-ntcp2-session-confirmed-payload`.

- SSU2 peer-test and RelayIntro proximity uses Java 2.14.1
  `UDPTransport.isTooClose` prefixes (/16 IPv4, /32 IPv6). These
  differ from the admission and tunnel-diversity masks. Snapshot the
  local address outside session registry locks. Check both selection
  and delayed transmission after an address change. Keep unknown-host
  controls in `test-ssu2-control-plane`.
  Count one exhausted round per family only if all five selections
  miss. Keep skipped requests and delayed send outcomes separate.
  Exercise early and late winners and reset on transport restart in
  `test-transports-prestart-send`.

- Charge a subnet to the admitted transport session owner. A failed
  NTCP2 candidate and a late SSU2 migration must not change another
  session's count. Snapshot the address on the session's thread and
  transfer the charge only after path validation. Review cleanup and
  restarted executors with `test-transports-prestart-send`.

- For Java 2.14.1 direct sends, compare the two MetaLeaseSet branches
  in `OutboundClientMessageOneShotJob` with `MessageStatusMessage`.
  Code 22 means verified Meta, 21 missing LeaseSet and 16 no local
  tunnels. Keep Meta out of the routable cache, including after
  decryption. Exercise ordinary and I2CP waiters on one lookup in
  `test-destination-leaseset-session`. A malformed Meta reply must
  not consume the pending request or bind an ECIES peer. In
  `test-i2cp-session-lifecycle`, inspect actual MessageStatus frames
  by session and nonce through a following ordered GetDate reply.
  Preserve zero-nonce suppression, timeout retirement, late tunnel
  loss and coalesced requests with distinct destination identities.
  For encrypted replies verify the daily outer store key, both
  signatures and the inner destination signing key. Java permits
  authenticated padding after the inner record. The b33 address
  carries the original signing key, not the daily blinded key.
  Keep BlindingInfo credentials connection-local and refresh an
  encrypted entry only with matching blinding authority.

- I2CP delivery statuses cover Java codes 0..23: 0 Available is
  incoming-only, 1 Accepted is a nonterminal admission notice, and every
  code 2..23 settles a token once (including LocalSuccess/LocalFailure 6/7,
  RouterFailure 8, NetworkFailure 9, BadOptions 12, Overflow 13,
  SendFailureExpired 14, LocalLeaseSet 15, NoLocalTunnels 16,
  UnsupportedEncryption 17, DestinationFailure 18, BadLeaseSet 19,
  ExpiredLeaseSet 20, NoLeaseSet 21, MetaLeaseSet 22, Loopback 23).
  Reserved SEND flag bits outside Java's defined mask return BadOptions;
  reliability hint bits do not override session policy. With
  `i2cp.messageReliability=none`, emit no outbound status (including
  Accepted) while payloads still deliver. Bound pending deliveries to 256,
  allocate a CSPRNG token that cannot collide with publication tokens, key
  by owner generation+nonce, and arm one timer for the earliest deadline.
  ACK correlation is requested through an ElGamal DeliveryStatus clove or
  ratchet ACK request, bounded to 256 entries/32 NSR tokens and rolled back
  on wrap failure; once a token times out or fails, a late ACK/lookup
  completion must emit nothing. Local delivery precedes tunnel readiness;
  self-send is Loopback; missing/expired local LeaseSet and no-local-tunnels
  use their specific codes; Stop clears pending state without emitting
  statuses. BestEffortFailure/NetworkFailure is only a client retry hint,
  not authorization for a second native terminal status. Keep the
  `test-i2cp-delivery-status` and lifecycle frames aligned with the wire
  code table.

- A LeaseSet lookup's send-drop and timeout callbacks use the same service
  thread authority: the exact registered request and its active attempt.
  A matching destination hash alone does not authorize work after a reply,
  retry or cancellation. Remove terminal work before running completions.

- Select and retire an expired remote LeaseSet under one cache lock.
  Keep a local owner so destruction occurs after unlocking. A near-expiry
  lookup requests refresh outside the lock; DatabaseStore owns the only
  verified publication path and callbacks must not repopulate that snapshot.

- The reference/vector lane can report 24 successes and two known gaps
  while explicitly skipping differentials without --binary. Focused native
  group counts (10/3/9) are a different suite. Trace each harness invocation
  before promoting compatibility controls to a Java interoperability claim.


- Review both I2NP Data framing and client-output I2CP frames when auditing
  payload capacity. Outbound framing uses CreateI2CPMessageFrame so header
  and optional metadata admission precede addition/allocation; keep maximum,
  SIZE_MAX, null and metadata-prefix controls in the existing I2CP target.


- I2CP Data payload admission subtracts the occupied I2NP geometry and
  four-byte prefix from actual capacity before any write. Both direct and
  fallback sends share AppendI2CPDataPayload; its nonoverlap requirement is
  a caller precondition, not an overlap detector. Preserve nonce failure
  replies and the pinned Java baseline when adapting upstream bounds fixes.

- Empty datagrams remain valid across V1/V2/V3/raw. Reject null/nonempty
  input before session creation, but give signing/framing backends backed
  storage for empty input and avoid constructing null pointer ranges.
  Observe framed output in the existing version-dispatch regression rather
  than treating a nullable session's early return as payload validation.

- Gateway hardening must preserve tunnel ID, inner message bytes and the
  serialized inner/outer lengths in both copy and in-place paths. Allocation
  reservations include the inner I2NP and gateway headers. Refusal of invalid
  local geometry is not a new wire format; follow nullable results through
  transport consumers before treating the factory change as integrated.

- Protocol logging must not echo unknown command tokens or complete
  parameter/header buffers, even for CONNECT/SEND/NAMING with public
  expected fields. Keep wire replies unchanged while logging fixed
  operation/outcome summaries; arbitrary extra operands can hold secrets.

- ECIES-origin LeaseSet1 must be refused before parsing or replacing a
  client cache entry: LS1 cannot supply the static ECIES peer binding.
  Mask DatabaseStore option bits before classification and retain a signed
  plaintext LS1 positive control. A provider/session source comparison
  does not establish live exchange parity with a newly released Java tag.
- NTCP2's first 64 inbound SessionRequest bytes have a dedicated 10 s
  service-owned read deadline. Cancel it before crypto handoff; atomic
  generation revocation plus weak executor dispatch protects cancellation
  from later handshake threads. A delayed cancel must not cancel a successor.
  Padding, PQ bytes and SessionConfirmed still depend on the sweep until
  socket ownership across the establisher/service executors is resolved.
- NTCP2 pending admission keys canonicalize IPv4 as /32, IPv6 as /64 and
  mapped IPv4 as its native address. Use the same function in both acceptors,
  promotion and removal; original remote endpoints remain unmodified. The
  policy serializes simultaneous handshakes within a /64, so it needs live
  shared-prefix compatibility coverage. It does not bound established peers.
- Pending NTCP2 handshake slots are keyed by address but owned by a specific
  session. Completion and removal must compare the stored shared owner before
  erasing; a delayed completion must not release a successor's admission slot.
  This is a local lifecycle invariant and changes no handshake bytes.

- NTCP2 body reads always enter `Receive()`, including buffered data, so the
  body deadline and shared callback ownership have one path. Never restore
  `available()` plus a synchronous TCP read as an event-loop optimization.
  The equivalent tunnel prefetch/coalescing paths are removed: an empty
  `Stream::Send(nullptr, 0)` initiates the SYN and `Receive()` enforces
  asynchronous input/backpressure. This does not bound idle length reads or
  resolve NET-172 establisher ownership, admission and options negotiation.
- SAM: an unrecognised control line is never logged verbatim (it can carry
  `DESTINATION=` private keys or `PASSWORD=`); report length/field count.
  `SESSION ADD`/`REMOVE` share the `SESSION CREATE` name rule, and quoted
  `ID="…"` replies are sanitized. `DESTROY SESSION` flushes the terminal
  status before closing, bounded by the reply deadline.
- A decrypted LeaseSet2 keeps an immutable outer-layer marker for layout and
  freshness; never decide the wire layout from the overwritten store type or
  read the buffer without `IsValid()`.
- A RouterInfo option value is one length-prefixed string, so commas stay
  inside it (`pq=4,3`); two strings around a raw comma make the descriptor
  unparseable. Assert the sealed bytes.
- For SAM numeric bounds, equal prefixes sort by length. A third
  component makes 3.0.0 greater than 3.0. Java compares the candidate
  3.0 as 3 only for MAX. Preserve the RFC 7616 binding to `nc`.
- An encrypted LeaseSet2 layer-1 plaintext is one region of
  `1 + 32 + lenInner` inside the declared `lenOuterCiphertext`; the signature
  prefix must equal what the reader reconstructs.

- A signature-valid RouterInfo whose only address is unusable is parseable and
  storable for the Java 54-minute grace. Tests assert
  `!HasValidAddresses()`, `!IsPublished()`, `!IsReachableBy()`; never
  `IsUnreachable()` (DB-119, corroborated by `test-routerinfo-rsa-reject`).
- Post-2.14.1 Java `ad5c5e91` address-selection rules are adapted statically
  while the stable comparison target remains 2.14.1: parser and selection
  reject IPv4-mapped/embedded IPv4 IPv6 literals (`::ffff:x.x.x.x`, `::w.x.y.z`,
  `::ffff:0:w.x.y.z` and any host text containing both `:` and `.`), concrete
  hosts determine family so conflicting caps never create phantom addresses,
  and all bounded valid candidates (up to 32) remain selectable through
  `SelectAddress` (matching static key, then endpoint v4 address or v6 /64,
  then published, deterministic fallback) rather than only the first legacy
  slot. Family mutations update all candidates. SSU2 Yggdrasil hosts are
  retained only in the legacy diagnostic slot: they never contribute
  `eSSU2V6`/published/reachable or strict selection (`GetSSU2V6Address`,
  `SelectAddress`, SSU2 introducer/PeerTest paths), and
  `GetDiagnosticSSU2V6Address()` is diagnostic-only for `routerinfo -6`.
  Regression: `test-routerinfo-java213-parsing`,
  `test-ssu2-address-negotiation`.
- An origin-form `Host` without a port is valid and defaults to 80; only
  CONNECT requires an explicit port. `Connection` option tokens are
  case-insensitive, so websocket upgrade detection uses
  `HasConnectionUpgradeToken()` in both the tunnel parser and `HTTPProxy`.
- The default `i2cp.leaseSetEncType` (`6,4`, `4,0` without ML-KEM) makes
  hybrid+X25519 valid; only two hybrids or hybrid+ElGamal are invalid.
- `AddressBook::GetAddress()` must strip an explicit `.b33` before reading the
  final label; otherwise `<b32>.b33.i2p` yields the literal `b33` and every
  explicit b33 name fails closed.

- LeaseSet2 encryption selection uses `IsSelectableLS2EncryptionKeyType`:
  ElGamal and ECIES-X25519 are universal, EC_P256/P384/P521 are never
  selectable, and hybrid types require the runtime ML-KEM probe. `i2cp.leaseSetEncType`
  and the preferred type must name a key actually installed.
- SSU2 introducer selection and HolePunch verification read
  `SSUExt::GetIntroducers()`; the netDb thread prunes the live vector under the
  same `SSUExt::mutex`, so never iterate or index `address->ssu->introducers`
  directly in transport code. Local add/remove/update and `RouterContext`
  clears take that lock. Wire fields (`itag`/`ih`/`iexp`) are unchanged.
- The comparison target is I2P Java 2.14.1
  (`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`); 2.13.0 citations and fixtures
  are historical and must keep that provenance. Post-2.14.1 `ad5c5e91`
  adaptations (address selection/embedded IPv4/Yggdrasil SSU2 exclusion) are
  documented separately and do not relabel stable-target evidence.
- Outbound transport priority is a Strategy in `TransportConnector.h`:
  `false` advances to the next transport, but a pending SSU2 endpoint reports
  `true` to preserve Java's one-establishment-state behavior.
- Direct-only DatabaseStore/DatabaseLookup policy depends on preserved clove
  origin; never relabel tunnel-delivered messages as direct.
- `test-transport-connector` checks only static mapping/short-circuit behavior;
  live NTCP2/SSU2, PeerTest, tunnel and Java-peer evidence remain pending.
  Socket-free negative matrices (`test-ssu2-payload-blocks`,
  `test-i2np-database-bounds`, `fuzz-i2np-database`) are preferred over a
  fixture-only check for parser boundaries; they do not prove live
  interoperability.
- Streaming admission follows Java `ConnThrottler`: `StreamingConnectionThrottle`
  keys windows by remote static key and checks day, hour, minute per peer and
  in total. Per-destination `i2cp.enableAccessList`/`enableBlackList`/
  `accessList` and `i2p.streaming.limitAction` now parse bounded peer lists
  (64 KiB/4096 entries/1024-byte tokens; hashes, destinations, `.b32.i2p`,
  and local-only `.i2p` resolution with no query/clearnet lookup), with both
  list flags reproducing Java's blacklist-all/empty-access-deny semantics and
  oversized lists failing closed. Access/blacklist denials are always silent
  before counters regardless of `limitAction`; filter denials follow the
  effective `limitAction` (drop/reset/http/http503/custom) with
  `Retry-After: 0` and port 443 reset except explicit drop. Destination
  reconfigure propagates to per-port destinations; a partial reconfigure
  preserves the access policy. `i2p.streaming.blacklist` is an immutable
  startup snapshot and echo/ping obey access/filter policy. Java differential
  runs remain pending. SAM 3.3 `LISTEN_PROTOCOL`
  routing and local HTTP Basic/Digest and SOCKS5 RFC 1929 auth are implemented
  statically; live Java differential runs remain pending.

- Blocklist grammar is the Java text format with documented divergences:
  hostnames are skipped (no DNS), only the `;` IPv6 form is accepted because
  the last `:` separates the reason, and IPv6 ranges/CIDR plus GeoIP countries
  are unsupported. Freeze the path before netDb reads cached RouterInfos.
  Reload under the same authority, validate a complete nonempty replacement
  and hold one snapshot for the hash and all addresses of a cached router.
  Preserve the last snapshot on rejection and revoke reload at Stop.
  Exercise parallel readers and the final-component link checks in
  `test-blocklist-enforce` without resolving names or logging operands.
- Mixed fixtures require both Java SAM `I2PClient.PROP_TCP_*` properties,
  verified RouterInfo bytes before seeding and the same peer identities
  after shutdown. Compare eight HELLO cases per bridge separately from
  four SAM streams. Require 66,059 bytes each way and clean EOF. Keep
  the 1234/2345 I2CP payload ports distinct. Java SOCKS5's successive
  2 and 4 refusals are separate frames on this pinned tag.
- Match `CanQueueDatabaseLookup` with `NetDb::HandleDatabaseLookupMsg`.
  Check the origin and local role again after queuing. Explicit RI and
  LS lookups can reach an ordinary visible router. Preserve live peer
  context for direct DSRMs and never inherit that authority in a copy.
- NetDb lookup budget: 14 replies per 120 s reply tunnel when floodfill, 3
  otherwise; a non-floodfill drops EXPL and ANY before the throttle is charged.
- Tracker accounting matches Java `TrackerClient`: `left` is the whole-torrent
  remainder (phony 1 without metadata) and `event=completed` requires every
  piece to be verified, while local Seeding/promotion remain selection-based.
  Advertised intervals are floored at 15 minutes and raised by a larger
  `min interval`; the internal failure ladder is capped at 30 minutes.
- Address-book merges preserve existing destinations (Java `Daemon.java`).
  Check conflicting entries within one source separately. Keep source
  grants tied to the durable index. Ignore stale grants after index loss
  and treat a failed inspection differently from an empty index. Never
  promote authority after a lost write acknowledgment.
- Compare Streaming against Java `Packet.java` with unsigned 32-bit wire
  sequence numbers. Keep the initial sentinel separate. Exercise packet
  2 before 1 after the handshake, a saved duplicate, a late canceled
  acknowledgment and an empty receive gap at the SYN retry limit.
  Compare the NACK count against actual missing packets. Pacing on a
  monotonic clock still needs a strictly positive credit interval.
- Address-book feed origin is not command authenticity. Proposal 112 signed
  entries use trimmed/lower-case `name=dest` canonical preimages and verify
  `sig`/`oldsig`; signed actions still stage in an explicit local review
  queue while cross-feed origin and tombstone restrictions remain.
  Ordinary property-bearing entries (`#!k=v`, including `date`/`expires`
  metadata) require the same canonical Java signature over name, destination
  and properties sorted by UTF-16 code units (excluding `sig`) before merge
  or conflict counting. Verified properties are passive model data, keyed
  by name and primary identity hash, and persisted as bounded `#prop` comment
  rows in `entry-sources.txt` without changing the index or hosts export.
  Keys are capped at 255 UTF-8 bytes and values at 4096 UTF-8 bytes, with a
  separate native 8 KiB whole-line bound; malformed, unsigned or altered
  entries fail closed and stale rows are pruned individually.
  Properties never drive actions, origin, tombstones or export authority;
  keep the review gate and cite `test-addressbook-actions` and
  `test-addressbook-persistence`; do not describe source ownership as
  authenticity.
- Java floodfill configuration is a runtime policy: `router.floodfillParticipant`
  accepts `true`, `false` and `auto`, defaults to `auto`, and hidden mode
  overrides it. The local false-default boolean is not an equivalent alias;
  implementing the monitor is a separate policy task.
- Durable magnets, eight-slot upload admission and layered torrent bandwidth
  queues are Java I2PSnark behavior (`SnarkManager`, `PeerCoordinator`,
  `BandwidthManager`), not consequences of tracker-wire parity. Track restart,
  admission and fairness separately from protocol serialization.

- NTCP2 padding has **two** columns: SessionRequest 880/1264/1648 and
  SessionCreated 848/1168/1648 for v2/v3/v4/v5; v5 requires
  `1648 + 1648 == 3296`. The old 1136/1616 values were an "Enc len" column
  misread; do not restore them or collapse the two columns.
- NTCP2 data-phase AEAD failure is a probing-resistance contract: drain
  18..1041 random bytes with a 10 s deadline, then reason 4; a stalled frame
  sends reason 14 at 30 s. Clock skew gets SessionCreated first and reason 7
  only after SessionConfirmed. A foreign netID is reason 17 plus a ban, not a
  signature failure.
- SSU2 firewall keepalive is a service-thread bounded loop for Unknown or
  Firewalled families with an open SSU2 port: 30 s window/15 s strict
  cutoff, four slices keyed by connection ID, 3 s short loop when pinging,
  at low capacity or floodfill, 25 s otherwise, 256 sessions per tick and
  a single IPv4 ping per tick when collapsing for a published SSU2 v4
  address whose port matches the listening port outside symmetric NAT.
  Firewall pings use one padding block without immediate ACK, reliable
  state or retransmission; outbound and inbound classification excludes
  them from activity/byte counters so idle termination remains
  authoritative. ACK-only replies still refresh activity under the older
  broad accounting rule; that residual stays explicit.
- SSU2 HolePunch/Introduced accept only DateTime, Address, RelayResponse,
  Padding and Termination. PeerTest msg 5 never publishes an address; msg 7 is
  corroborated against the Charlie learned in msg 4; msg 4→6 targets pass
  endpoint/reserved/blocklist checks. PeerTest/HolePunch accept `ver` 2..4.
- In `SessionConfirmedSent`, validate the entire Data payload. An explicit
  ACK must reach packet zero, possibly after a gap, and stay below the
  next send number. Authenticated Data without an ACK can confirm a lost
  first response. Termination takes precedence. Check the original
  endpoint, encrypted initial fragment, deadline and retry budget before
  repeating ACK 0 on the responder. A version-rejection Retry with token
  zero needs a fresh token. Consume a nonzero Retry token only once.
  RouterInfo blocks require the single-fragment byte 0x01.

- Ratchet NSR selection follows Java `RatchetSKM`: the first inbound tagset
  that receives a tag selects the outbound split; a lost latest NSR must not
  break Bob→Alice traffic. NSR payloads carry no Termination/NEXT_KEY/ACK.
- Inbound NEXT_KEY ratchets only the current inbound ES tagset: require 128
  consumed tags, reject a pending replacement within 30 monotonic seconds
  of its receive timestamp, then allow a fully validated older pending
  tagset to be replaced, publish it before tag creation, and promote it only
  on the first authenticated tag while shortening the old set to 30 seconds.
  Clear the pending receive timestamp on promotion/reset/termination. A
  duplicate/early key must not create a tagset; first tag also promotes the
  matching pending outbound NSR split and confirms correlated NSR delivery
  tokens. Keep the 8 split/180-second reply bound and clean both inbound sets
  on termination/expiry.
- RouterInfo RSA-signed identities are rejected on the netDb path (Java
  `DatabaseEntry` DoS policy); `i2cp.leaseSetEncType` accepts exact decimal
  tokens only and rejects multiple hybrid or ElGamal+hybrid combinations;
  unknown LS2 key sections are retained inert.
- b33 two-byte signature-type flags are rejected like Java 2.14.0. The
  provider-free Ed25519 verifier rejects non-canonical `S`; the live path is
  OpenSSL.
- SSU2 PQ fallback is authorised only by the signed RouterInfo advertisement;
  NTCP2 prefers the negotiated hybrid version without random classic sessions.
- Reseed `netid` (Proposal 147) is appended to SU3/directory URLs and server
  selection uses Java's two-server/100-RouterInfo acceptance threshold;
  `test-reseed-netid-url` pins URL composition. Do not reintroduce a
  single-server acceptance or a cleartext fallback.

- Garlic cloves carry two origin bits: `fromClove` and `fromTunnel`. A clove of
  a directly received garlic may carry a DatabaseLookup and keeps a
  DatabaseStore reply token; a clove of a tunnel-delivered garlic drops
  lookups and stores without token/ack/relay. Never collapse the distinction.
- A MetaLeaseSet is valid only with zero revocations and header `expires` equal
  to the latest entry: Java re-serialises that canonical form before verifying.
  Do not restore the old one-way clamp.
- Reply-key 0x12 remains parse-only in the 2.14.1 comparison:
  `ParseDatabaseLookupReplyKeyBlock` accepts its 32-byte X25519 public-key
  form with no tag-count/tag byte, while `ParseDatabaseLookupReplyKey` and
  `CanEncryptDatabaseLookupReply` reject it. Keep the derived mode closed
  until a specified KDF and interoperable sender exist; do not answer
  cleartext or charge lookup throttle for the dropped request.
- DatabaseLookup exclusions accept 0..512 hashes (16 KiB), reject >512 or a
  truncated list before allocation/throttle charging without partially
  resetting a decoded set, and the send factory fails closed above 512
  instead of emitting count zero. Search replies return at most three
  referrals (`NETDB_LOOKUP_MAX_ROUTERS_RETURNED`); the larger 16-hash bound
  remains incoming-reply retention/exploratory selection only. Cached
  RouterInfo lookups answer any fresh cached entry within the one-hour
  delay on either role, with hidden/unreachable/route/throttle checks
  unchanged. Exercise these in `test-netdb-lookup-wire-bounds`,
  `test-netdb-store-lookup-hardening` and `test-i2np-dispatch-policy`.
- Bind a DSRM to the original attempt, its peer and the selected
  return route. Parsing a full sender field cannot establish authority.
  Keep the client encrypted-reply path separate. Recheck `DiscoveryPath`
  on retries and delayed referrals after loss of a tunnel pair.
  On client sends trace `ContainsLease`, `RefreshPeerLeaseSet` and the
  exact shared path expiry through both selection and final dispatch.
  Bind a multi-day `BlindedRenewal` to the earlier and requested public
  store keys. Carry it only through the synchronous completion for the
  matching generation. A cache read cannot supply this authority.
- For the isolated I2PSnark driver, inspect the Java unannouncer and native
  `FinishTrackerResponse` before changing the stop barrier. Require EOF,
  unchanged metainfo on the stopped Java receiver and both final stream
  closures. Keep identity bindings across topics and retain deadlines.
  Preserve the 512 KB/s Java caps; clear the pinned estimator only as the
  harness documents, resend outstanding requests and retry stalled pinned
  peer requests after a ten-second zero-progress window, re-add a
  tracker-recorded destination hash for a peerless stalled Java transfer
  after tracker discovery through the pinned coordinator with a ten-second
  throttle and estimator clear, and keep the 180-second final recheck
  budget inside the overall application deadline.
- Transport request-flood RIs are forwarded only by a floodfill and within the
  3/90 s per-key budget. netDb uses deterministic 1024/1000/4000 caps, not
  Java's probabilistic pdrop.
- A RouterInfo cache file is trusted only when `routerInfo-<base64>.dat` matches
  the parsed identity; `.dat.tmp-*` staging and mismatched names are removed.

- `PlanTunnelBuildRecords()` is the only authority for the hop↔record mapping;
  a path it rejects fails the build before a byte is written. Inbound reserves
  the phony slot (`MAX_INBOUND_HOPS`). `CreateBuildRequestRecord()` returns
  `bool` and zeroes the whole record on any failure.
- A transit build request is deduplicated by its derived reply key (bounded
  8-minute/4096-entry decaying table, key never logged). Relayed requests carry
  Java's ~25 s expiration and replies ~60 s, not the generic 8 s; build payload
  sizes are exact.
- The dispatcher applies the Java `MessageValidator` window (90 s past, 240 s
  future) before the type switch and exempts `TunnelData` (endpoint IV filter).
  Duplicate suppression is the `DecayingHashSet` msgID+expiration-second+salt
  form; cloves are excluded because each destination has its own salted filter.
- A clove payload announces 1..32 cloves. A stale or foreign clove is skipped
  and the walk continues; only broken framing stops it. The tunnel-only clove
  allowlist applies to `fromTunnel` garlic; a direct garlic additionally allows
  `TunnelTest`. Targeted ROUTER/TUNNEL dispatch uses the stricter
  `IsAllowedTargetedCloveMessageType` allowlist (DatabaseStore,
  DatabaseSearchReply, DeliveryStatus, TunnelBuildReply,
  VariableTunnelBuildReply, ShortTunnelBuildReply) before local or remote
  action; rejected types increment `disallowedCloveType`. Nested garlic is
  rejected in every delivery path. ROUTER-mode ECIES and ElGamal cloves
  addressed to the local router are delivered locally through the clove
  handler/shared dispatcher preserving origin metadata and original
  expiration; remote targets forward directly for direct garlic or through an
  outbound tunnel for tunnel-origin garlic. Remote tunnel-mode forwarding and
  tunnel-origin ROUTER forwarding extend old expirations to at least now+20 s
  (`GetCloveForwardExpiration`), while local delivery and direct ROUTER
  forwarding keep the original expiration. ECIES compact clove headers round
  `(expiration+500)/1000` with uint32 saturation and reconstruct
  `seconds*1000+500`, carrying the validated compact expiration through
  `I2NPCloveExpirationScope`; `CreateI2NPMessage` clamps injected expirations
  to the compact maximum. Use `I2NPCloveForwardObserverScope` only as a test/
  diagnostic seam; production dispatch has no observer. Regression:
  `test-garlic-clove-policy`, `test-i2np-dispatch-policy`.
- Reuse and fresh selection share `IsRouterUsableForTunnel()`; a failed or
  test-struck path is never recreated. Tunnel tests use a 7.5–15 s per-path
  deadline and three consecutive strikes, and `TestFailed` is never published.
- Java B1/B2/B3 payload-size normalisation is not implemented; only the
  1912-byte target padding exists. Do not approximate the buckets without the
  reference boundaries.

- SAM `PORT` is the local UDP forward socket; the I2CP receive port is
  `LISTEN_PORT` (default 0/PORT_ANY). Use `ResolveSAMSessionListenPort()` and
  `SAMStyleListenProtocol()` (17/19/20 for DATAGRAM/DATAGRAM2/DATAGRAM3) so a
  subsession is keyed by `(STYLE, protocol, LISTEN_PORT)`. Never register a
  receiver on the forward port or key a non-RAW subsession on protocol 0.
- An established SAM control connection is never closed for idleness: Java
  calls `setSoTimeout(0)` after HELLO. Only HELLO (60 s) and a partially
  received command line are bounded. `STREAM ACCEPT` and `STREAM FORWARD` are
  mutually exclusive per port (`ALREADY_ACCEPTING`); a queued ACCEPT must be
  re-armed after the armed one is torn down. A forwarder does not parse
  commands after its OK reply, but it must keep a passive control read armed
  to observe peer EOF/error and release the forward acceptor; discarding
  unexpected bytes is safer than leaving the registration stale.
- With non-strict I2CP authentication, unauthenticated DEST_LOOKUP and
  GET_BANDWIDTH_LIMITS requests are permitted and do not establish a
  principal. An authenticated CREATE_SESSION with a corrupt signature leaves
  the pending principal set; the session-status path refuses while pending and
  the connection closes without a status reply. Strict mode denies direct
  CREATE before parsing the body and closes.
- Streaming custom `limitAction` responses are operator-supplied HTTP bodies:
  validation requires an HTTP/1.x status line, CRLFCRLF terminator and the
  size bound, but does not reject a 2xx status; Java likewise forwards the
  configured custom bytes. Invalid-shape tests must use a missing terminator
  or non-HTTP prefix, not `200 OK`.
- SAM version bounds are compared numerically; an unparsable/empty MIN/MAX is
  `NOVERSION`, not `I2P_ERROR` (which is reserved for a line that is not
  `HELLO VERSION` or a duplicate parameter).
- `.b33.i2p`/implicit long-label names are blinded destinations
  (`AddressBook::GetAddress`), not address-book keys. A type-42 BlindingInfo is
  keyed by the unblinded signing key and its 32-byte DH private key or PSK is
  passed to `RequestDestinationWithEncryptedLeaseSet`; HostReply uses Java's
  1/2/3/4/5/6 codes. Keys/secrets are never truncated or logged.
- Datagram framing is per send (`eDatagramDefault` keeps the session default);
  receivers are keyed by `(protocol, port)` with 0 as the explicit catch-all
  and no port-to-wildcard promotion. Raw receivers refuse 6/17/19/20 and a
  0xff protocol byte is 0.
- Streaming: a retransmitted SYN for a closed stream is dropped by the bounded
  recently-closed set and answered with one RESET; over-limit/throttled/backlog
  SYNs are RESET; no data after CLOSE/RESET. TIME-WAIT/FIN retention and
  SYNACK-before-LeaseSet ordering remain open divergences.
- CLS1 (CreateLeaseSet) is DSA-only and fail-closed; do not guess per-type
  private-key offsets. CLS2 follows the `i2cp.leaseSetEncType` order and
  compares derived keys.

- HTTP proxy pages/logs never echo a client `Host`/path or the configured
  outproxy URL (it can carry `user:pass@`). Only `http`/CONNECT-`https` are
  proxied; other schemes get 403 before resolution. `proxy.i2p` is a reserved
  local fixed-reply host (case-insensitive with trailing dots removed): `/`
  returns 200 cached text/plain, `/add` and `b32` without a query return
  409, `/b32` with a query returns 400, other paths 404, and CONNECT or
  connect-only mode returns 403; it never performs address-book lookup,
  helper extraction, outproxy selection or mutation. Outproxy exhaustion
  returns 503 with the proper reason phrase. Address-book lookup failures
  map ordinary names and short `.b32.i2p` (<60 total) or `.b32.i2p.alt`
  (<64 total) hostnames to 502, a 52-character b32 label to 504, and
  malformed 61..63-total-character `.b32.i2p` or other malformed b32 labels
  to 400. Clearnet
  requests require a dotted name or IPv6 literal after removing all trailing
  dots; single-label names are 403 before any resolver. Proxied responses use
  client-response mode to strip hop-by-hop/disclosure headers and remove
  `Set-Cookie` Domain attributes for shared public suffixes `i2p`, `b32.i2p`,
  `i2p.alt` and `b32.i2p.alt` (optional leading dot/quotes, case-insensitive,
  trailing dots removed) while preserving ordinary site domains. Digest is
  opt-in MD5/SHA-256 with a bounded nonce cache; Basic remains the default.
- A stopped server tunnel must close its live streams/sockets and be
  restartable (`I2PServiceHandler::Terminate` is virtual; `Stop(bool forced)`).
  `filterDefinition` is evaluated by the streaming admission predicate before a
  stream or SYNACK exists; a filter denial follows the effective
  `limitAction` (drop default, reset/http/http503/custom) with `Retry-After: 0`.
  `targetForPort.<port>` selects the upstream by
  accepted local port (443/22 without a mapping is reset); only port 0 or
  `defaultacceptor=true` owns the destination-wide acceptor.
- HTTP server-tunnel keep-alive/pipelining is sequential and safe: each
  parsed request opens a fresh backend with forced `Connection: close`
  (except a validated 101 upgrade), applies policy/header rewrites per
  request, and never forwards coalesced bytes raw. Validate request/response
  Content-Length/Transfer-Encoding/chunked framing, HEAD/1xx/204/304 and
  close-delimited responses; bounding is 16 KiB pending pipeline, 100
  requests, 15 s first header, 130 s keepalive header, 60 s response header,
  300 s I/O idle, and bounded client/backend write queues. `keepalive.i2p`
  defaults true. Gzip and upgrade disable reuse; malformed or excess bytes
  close rather than reaching a backend.
- Reseed never deletes cached peers from a bundle: stale entries are skipped
  and counted. Administrative reseed is a cancellable job with per-phase and
  per-host deadlines (`RequestReseed`/`ReseedState`); `reseed.disable`/
  `i2p.noReseed` disable it, and `reseed.proxy` credentials are never logged.
- `ADDRESS-ADD` never re-points an existing name (`ADDRESS-REPLACE` is
  explicit). A subscription `#!action=delete` retracts only names whose
  recorded origin matches that source, via the bounded `entry-sources.txt`
  sidecar. b33 names are never negatively cached. All address-book artifacts
  use the atomic no-follow writer. HTTPS subscriptions use TLS 1.2+,
  `verify_peer`, SNI/hostname verification and bounded operator anchors under
  `certificates/ssl` (invalid/unsafe anchors fail closed). Redirects allow at
  most five I2P-only `http`/`https` hops, reject downgrade/fragments/controls,
  normalize dot segments and open a new stream; ETag/Last-Modified/origin/
  retry metadata stays keyed to the original source and conditional
  validators are sent only there. Secret paths/queries stay out of logs.
- BOB is loopback-only legacy: 16-session cap, 4 KiB command lines,
  `getkeys` requires `bob.allowgetkeys`, no operand logging. `inhost`/`outhost`
  accept IP literals synchronously or ASCII hostnames through the bounded
  8 s asynchronous resolver; `.i2p`/`.i2p.alt` names are refused before DNS.
  SAM UDP forward `HOST` has the same literal/hostname split with a 60 s
  deadline, and I2P destination names are never sent to the system resolver.
  The I2PControl
  AF_UNIX path is owner/type-checked, 0600, removed only while it is this
  process's socket and requires a same-UID peer. I2PControl password changes
  persist the native PBKDF2-HMAC-SHA256 artifact (not Java bcrypt), return
  the `SettingsSaved` boolean and invalidate tokens; the default password
  still requires loopback or peer-authenticated local access. Provisioned
  I2PControl TLS leaves are validated in memory and never replaced: only a
  direct-storage pair with both leaves absent may be created create-only
  (`AtomicCreatePrivate`), delegated leaves remain read-only, and partial,
  malformed or mismatched pairs fail closed with fixed diagnostics
  (`test-i2pcontrol-credential`, `control-security-static`). NTP needs
  three agreeing servers for a large jump; UPnP uses a 3 h renewable lease
  and refuses a same-host IGD.
- SAM `STREAM DIRECTION=CREATE|RECEIVE|BOTH` is a closed enum: CREATE
  suppresses LeaseSet publication and refuses accept/forward, RECEIVE
  refuses connect (`INVALID_DIRECTION`), and shared destinations never
  change publication policy. Unknown two-word SAM commands answer a
  sanitized `<DOMAIN> STATUS RESULT=I2P_ERROR` and keep the connection;
  only a bounded ASCII domain token may be echoed, never operands.
- Address-book signed entries verify over Java's trimmed/lower-case
  `name=dest` preimage with properties sorted by UTF-16 code units;
  ordinary property-bearing entries (including `date`/`expires` metadata)
  require the canonical signature before merge or conflict handling.
  Verified properties are passive model data persisted as bounded `#prop`
  rows in `entry-sources.txt` (key ≤255 and value ≤4096 UTF-8 bytes,
  separate 8 KiB native line bound); malformed, stale or altered rows are
  rejected or pruned without changing trust/origin/actions. Signed actions
  still use the explicit local review queue instead of Java's automatic
  apply. Exercise `test-addressbook-actions` and
  `test-addressbook-persistence`.
- Client-auth LeaseSet2 auth derivation must return the
  `AUTH_DATA_FAILED` sentinel on HKDF failure; `0` means no auth only.
  NetDb serves at most 1250 (floodfill) / 750 remote LeaseSets and keeps
  maintenance running offline in bounded 64-message/20 ms batches.
- I2CP `GetBandwidthLimits` uses the 16-word layout: client in/out
  (configured or router * 2/3), router in/burst, router out/burst, a
  one-second burst window, then zero reserved fields. `GetDate` echoes the
  router version only when the request carried a version string, and
  validates optional login options.
- Streaming drops any SYN with a nonzero sequence number before
  admission/state mutation, and rejects input above
  `MAX_COMPRESSED_PACKET_SIZE` (3072 + 23) before allocating or
  inflating a packet.
- SSU2 Bob-side PeerTest msg 1 validates Alice's `PeerTestValidate`
  transcript against the authenticated session identity and local Bob hash
  before Charlie selection or state allocation; missing identity returns
  `BobReasonUnspecified`, invalid fields/signature return
  `BobSignatureFailure`. `ssu2.firewalled4/6` forced status is applied by
  `RouterContext` at startup and cannot be cleared by a successful peer
  test; unpublished forced families keep their B cap but no direct endpoint.
- UPnP publishes an IGD external address only after public-routability
  validation (private, CGNAT, link-local, NAT64 and mapped forms refused);
  foreign mappings are never deleted, only owned mappings are renewed or
  closed, permanent-only lease error 725 is refused, and rediscovery is
  cooldown-bounded. The shared reserved table's 198.18.0.0/15 bound is
  `198.19.255.255`.

- `NTCP2BlockReader::Next()` checks the payload length before
  subtracting the 3-byte header width and reads the header through a
  bounded `.first<3>()` view. Keep the nonzero-cursor short-suffix
  regression; short Options blocks preserve the caller padding
  snapshot and absent Options use local defaults.

- Store/lookup targeting is shared capability policy: `IsUsableStoreTarget`
  filters floodfill/store/lookup targets by Java version/non-DSA/crypto/kind
  gates, while DLM search-reply neighbor selection stays unfiltered. Adaptive
  admission uses explicit `RouterInfoStoreSource` classes; tokenless direct
  and tunnel-origin stores are unsolicited publications, not lookup replies.
- Base `SSU2Session::HandleAddress` retains validation and
  `SessionCreated` receipt only; the effective PeerTest observation path is
  `SSU2PeerTestSession::HandleAddress`/`ApplyOurEndpoint`. PeerTest msg 4
  family rescheduling uses the already computed null-safe `v4` value.

- I2CP/SAM/client parity contracts are pinned by tests: plain hash HostLookup
  never auto-blinds (BlindingInfo is shared globally but only explicit b33
  names use it), non-strict initial auth allows DestLookup/GetBandwidthLimits,
  SAM SEND defaults are 0/0/raw-18 instead of CREATE defaults, and Streamr
  sends an immediate subscription followed by 2 s retries for five more
  requests. SOCKS5 UDP ASSOCIATE parses RFC 1928 headers and relays per
  datagram; direct datagrams accept the 61 KiB wire ceiling while SAM limits
  stay 31744/32768. Streaming counts active New/Open streams across inbound
  and outbound at `>= max`; `limitAction=http` emits the Java 429 response and
  reason-derived Retry-After, custom/503 replies are bounded, and port 443
  resets. IRC server options are wired through ClientContext; SSL forwarding
  fails closed with an explicit error.

- The December 2026 audit pinned strict full-consumption I2CP HostLookup and
  DestLookup parsing, type-4 long-key Destination acceptance, atomic staged
  LeaseSet2 key installation, and a bounded NTCP2 partial-length read
  deadline (30 s) with generation-fenced shared handshake snapshots. Do not
  revert these to fixed-size key accessors, permissive parser tails, or
  unsynchronized establisher pointers; live Java differential vectors remain
  separate evidence.

- Manual opt-in gates are policy: `build-linux.yml` `mixed-interop` is
  gated by `java_mixed_interop` (default false), and `check-workflows.pl`
  pins it. The job runs only on loopback/private netid 42 with seeded
  RouterInfo files and disabled reseed, proxies, BOB, TUI and I2PControl.
  Two isolated SAM listeners serve the same eight HELLO cases after I2CP
  transfer. The job reads no credentials and starts no web console. Never call it executed
  without the manual run.
- Boost `bool_switch` options (`ipv4`, `ipv6`, `nat`, `reservedrange`,
  `tunneldiversity`, `floodfill`) reject `=value` on the command line; put
  them in a private `i2pd.conf`. Remove a stale `router.ping` before
  restarting the Java harness, share one absolute client exchange deadline,
  and verify native compilation constants use `DATABASE_LOOKUP_*` (not an
  `I2NP_` prefix).
- Interop verdict checks are exact: `tests/interop/check-ctest-verdicts.pl`
  rejects missing/duplicate/unexpected/disabled cases and any
  failure/error/skipped body, requiring the eight named reference/vector/
  hybrid/identity/SU3 cases. `interop-vector-peer` runs production I2NP/
  I2CP/SAM parsers through `check-vectors.pl --binary` (30 s per-case alarm);
  accepted I2NP cases may require `checksum_valid:false`. The
  `i2np-header-bad-checksum` fixture belongs to `vectors/valid` and is an
  accepted typed parse; keep `docs/file-headers.md` synchronized.
- Identity exchange is bidirectional: Java signs serialized destination
  bytes for Ed25519, P-256, P-384, P-521 and RSA-2048, and native verifies
  canonical identity re-serialization, exact signature extent, and rejects
  altered signature/destination bytes. `IdentityEx`/`PrivateKeys` RSA
  verification defaults to DigestInfo; pass explicit `RawDigest` only for
  SU3/hash-operand paths and raw RouterInfo fixture controls.
- Reseed trust uses certs in `certificates/reseed` and revocations in
  `certificates/revocations`; legacy `.crl` under `reseed` remains accepted
  and `.crt` under `revocations` is ignored. Complete manifests are hashed
  and compared before publication; CRL signatures remain operator trust.
- `check-vectors.pl` stages decoded fixture bytes in a private `File::Temp`
  file before invoking the harness. Never pass a `.hex` manifest with
  comments/whitespace directly to a production parser: it must receive only
  decoded wire bytes. Keep the decoded-input contract and negative echo
  fixture synchronized in `check-vectors.pl`, the interop READMEs and
  `tools/tests/maintenance-checkers.t`.
- `IdentityExchange.java` must sign with the `SigningPrivateKey` returned by
  `KeyGenerator.generateSigningKeys(type)`, building the matching
  `Destination` certificate/padding. Reconstructing a plain RSA key from the
  tail of an I2CP key stream enters `DSAEngine`'s RSA self-verification path
  and fails on JDK 25; keep the CRT-backed generated key instead.
- Mixed Java/native router exchange: wait until Java's own services report
  started (`commSystem().isRunning()` and `clientManager().isAlive()`) and
  its RouterInfo has the network ID plus published NTCP2/SSU2 addresses on
  the expected ports before seeding. Never probe the Java NTCP2 port with a
  TCP connect/close: Java's `EventPumper` counts the resulting EOF as a
  blocked inbound IP for 43 minutes, resetting later loopback handshakes.
  Disable the Java installer-resource blocklist (`router.blocklist.enable=false`):
  its bogon list blocks 127.0.0.0/8 and makes Java reject loopback SSU2/NTCP2
  peers before the handshake. Set `i2np.udp.status=ok` so an isolated
  loopback Java router does not demote itself to firewalled without a third
  router for SSU2 peer testing, and keep `router.forceBandwidthClass=X` plus
  the interactive streaming profile so the sole peer is selectable. Java
  `RouterThrottleImpl` clamps `rejectStartupTime` to a 90 s minimum and
  declines inbound tunnel builds until then. Native creates one-hop router
  bootstrap tunnels automatically from `ManageInboundTunnels` /
  `ManageOutboundTunnels` as soon as it knows a peer, not only after the
  I2CP client connects; therefore start Java first, wait 100 s, then start
  native (and the client), so the bootstrap and client builds are accepted
  instead of marking the sole peer declined for 5.5 minutes. Allow the
  client 360 s and the script 480 s for native's probabilistic `IsBad()`
  unproven-profile retries. The ant-built reference omits `jbigi.jar`, so
  Java's `SystemVersion.isSlow()` is true and its RouterInfo advertises
  moderate congestion (`D`); native excludes `D` for client tunnels while
  allowing it for router bootstrap one-hop tunnels. Symlink the reference's
  prebuilt `libjbigi-linux-none_64.so` as `libjbigi.so` and pass
  `-Djava.library.path` to the Java processes so Java advertises normal
  capabilities (no `D`). Native cannot complete a peer test with one peer,
  so start it with `--trust.enabled=true --trust.routers="$java_hash"`:
  restricted routing makes `DetectExternalIP` set status OK and publish the
  `R` capability Java's `allowAsIBGW` requires for client inbound tunnels.
  Print the Java readiness hash before starting native and seed-mode
  capability diagnostics on failure. On failure print native startup/error
  lines and the Java router log files, not just the last tail lines.
- Cross-check the rest of the December 24 alignment when touching these
  surfaces: SOCKS5 RESOLVE BND.PORT=1, I2PControl knownpeers/self and Java
  NETWORK_STATUS ordinals, HostLookup timeout (15 s default minus 500 ms
  above 1.5 s), garlic clove 0x10 delay and tunnel 0x04 extended options,
  compact I2NP date rounding/half-second reconstruction, server-tunnel
  UA/POST defaults, and Torrent rules recorded in `openi2pd-torrent`.

- The bounded Sybil analyzer (`libi2pd/SybilAnalysis.{h,cpp}`) is pure and
  deterministic over caller snapshots; `daemon/SybilAdapter.cpp` resolves
  router metadata, local routing keys and optional hash bans. Implemented
  Java 2.14.1 v1 scope covers family/IP/IPv6/pair/routing-key/version/cap
  scores and opt-in memory-only timed hash bans (`sybil.*` options).
  First-heard/lookup-failure profile points, Java `blocklist-sybil.txt`
  persistence and automatic IP/hostname blocking remain explicit
  residuals; never copy HTML anchors into reasons or enable blocking by
  default. Stable target remains Java 2.14.1; do not confuse the reviewed
  Java master anchors with stable parity evidence.
- Client destination negative caching separates transient lookup keys
  (32-byte exact destination/store key, `MAX_FAILURES=3` per 2-minute
  window, 256 entries) from permanent unsupported-crypto identities
  (128 entries, canonical identity bytes only). Suppression and bad
  destinations never authorize a send/route; only terminal remote
  failures are charged. Reverse blind-data cache (`PROP-2005`) and receipt
  state/client sub-DB separation (`PROP-2006`) remain open; do not claim
  them from this negative-cache work.
- Sybil profile scoring now consumes bounded first-heard epoch-ms and
  two-bucket 24-hour lookup counters persisted in peer profiles with
  conservative NetDb attribution (known direct responder or single-peer
  fallback only). Opt-in blocking adds timed exact literal-address bans
  (1024 IPv4/256 IPv6) alongside 512 hash bans, rejecting own/reserved/
  private/loopback/multicast/hostname targets without DNS; combined
  `IsBlockedAddress` is enforced at transport/NTCP2/SSU2/netDb checks.
  The pure `SybilPersistence` module implements Java `PersistSybil`
  file shapes: deterministic gzip `sybil-analysis/results/sybil-<epoch>.txt.gz`
  with header/44-char base64 hash/finite double/% reasons (literal `%`
  escaped `&#x25;`, exact entity decoded on read), blocklist
  `sybil-analysis/blocklist-sybil.txt` with column-1 # comments,
  max-expiry merge, canonical literal IPv4/IPv6/base64 keys and 5-minute
  load grace, no DNS, plus retention planning (nonpositive disables,
  max(age, 2*frequency), 60 s floor, 1024-delete cap). Native deviations:
  strict finite doubles, deterministic sorting, canonical hash/keys,
  bounded report/line/entry caps and exact-entity rewrite stability.
  Daemon options `sybil.persistreports`, `sybil.retentionhours`,
  `sybil.loadblocklist` and `sybil.persistblocklist` drive stop-gated
  worker callbacks, persisted-cadence resume (latest + interval),
  no-DNS loaded-key application respecting own/reserved/table caps,
  max-expiry blocklist merge that refuses malformed/unrepresentable
  existing files, and retention removal through artifact I/O only.
  Protocol v8 kinds 15/16, private classes 22/23 and list types 48/49
  carry these operations; UI exposure of persisted status and live
  scheduling/storage/device validation remain pending.
- The core `BlindCache` is a bounded 64-entry cache with forward
  unblinded-key, destination-hash and current-day reverse store-hash
  mappings, explicit UTC date rollover, deterministic oldest eviction and
  `SecureBytes` secret/auth storage. NetDb owns the shared cache and
  lazily rolls/prunes it at helper boundaries; I2CP BlindingInfo converts
  millisecond expiries to Unix seconds (ceiling) and keeps key-only
  entries out of destination-hash mapping; NetDb/Destination decrypt
  cached encrypted LeaseSet2 entries into fresh inner destination entries
  and create FLAG_BLINDED mappings; destination-bearing entries forward
  sends; b33 cache misses create bounded default entries and can return
  cached destination identities. The explicit empty-FLAG_SECRET marker is
  preserved through I2CP/cache conversions and fails closed for
  cache-derived keys/decryption; wire blind types are preserved and
  unsupported types rejected rather than coerced. The pure Java-format
  `router.blindcache.dat` codec (header, 8 comma fields, timestamp ms
  semantics, canonical base64/identity checks, 64 KiB/64-entry caps) is
  wired to artifact kind 17/class 24 with a `BLC0` ENOENT-only marker.
  NetDb loads it only after Start, suppresses writes after read/parse
  damage, captures entries with `StateRevision` under one lock, writes
  coalesced dirty revisions on its maintenance thread outside the cache
  lock, retries failed writes and never writes on Stop/destructor.
  Empty required-secret markers fail serialization instead of emitting an
  unsecreted line; sub-second Java timestamps lose precision at the
  whole-second native boundary. Never hold cache locks across
  crypto/logging or artifact I/O.
- I2CP local LeaseSet authorization uses generation-fenced pending request
  receipts, bounded ordered lease snapshots, a five-failure exponential
  retry ladder (1..30 s), unchanged-lease suppression beyond a two-minute
  refresh margin and Java LS1/LS2 timestamp fudge. `Start()` reopens the
  request gate; stale/repeated completions and timers cannot overwrite a
  successor. NetDb/destination LeaseSet cache wrappers now keep immutable
  receipt metadata (`receivedAsPublished`, `receivedAsReply`, optional
  `receivedBy`) outside shared LeaseSet objects: validate candidate before
  duplicate merge; merge precedence follows Java (incoming receivedBy
  replaces stored and suppresses incoming RAR, otherwise RAR OR,
  publication flag always OR); answer lookups only for current public
  entries with RAP; protect RAR entries from cap trimming; install
  encrypted-LS2 inner entries with all-false receipts; cap destination
  cache at 750; duplicate/older valid pending completion returns the
  cached LeaseSet. Main NetDb now owns a bounded (4096) leaf pending
  LeaseSet lookup table with monotonic generations, strict deadlines,
  exact-generation completion/cancellation and restart clearing; stores
  matching a pending lookup receive RAR-only receipts and unsolicited
  stores RAP-only, and complete pending state only on Installed/Duplicate.
  Main lookup dispatch callers remain to be wired. I2CP tracks the bounded
  GetDate client version per connection and child sessions, uses Java
  VersionComparator ordering and selects legacy RequestLeaseSet (21) below
  `0.9.7` versus RequestVariableLeaseSet (37) otherwise; wire responses
  still carry no request generation, so a late response during an active
  successor is inherently ambiguous. Java 2.14.1 answers any fresh cached
  RouterInfo within the one-hour expiry delay on either role, regardless of
  local or requested floodfill capability; own/hidden/unreachable, route
  and lookup-throttle rules remain outside.

- SSU2 RouterInfo blocks accept an uncompressed RouterInfo when it fits
  exactly (`size + 5 <= len`); request-flood forwarding is granted only for
  an updated RI smaller than 3 KiB (3072 bytes), matching Java. Data packets
  insert periodic DateTime every 256 packets and record established-phase
  peer clock skew without terminating the session. Clean termination may
  include NewToken for Java's unspecified/termination/timeout reasons when
  a token is available and fits; a peer RouterInfo update during the data
  phase refreshes that token decision from the new signed capabilities
  (`ShouldSendSSU2Token`). PathChallenge/PathResponse framing accepts
  bounded non-8-byte challenge sizes while only an exact 8-byte response
  completes migration.
- LeaseSet2 encrypted outer expiration is relative to its published time
  and is NOT truncated to the next UTC midnight; only the 16-bit wire
  maximum clamps it. LS2/MetaLeaseSet properties must be sorted 7-bit
  ASCII keys and values with duplicate/malformed rejection: Java's
  non-UTF-8 property reserialization cannot round-trip non-ASCII bytes.
- NTCP2 Termination accepts a block of at least 9 bytes (trailing extension
  bytes ignored); a hidden non-floodfill router admits an explicit
  DatabaseLookup only for its own hash and returns only its own RouterInfo
  without cache/nearest-peer leakage. HTTP/SOCKS numeric-target checks
  canonicalize IPv6 literals and reject zone IDs, noncanonical embedded
  IPv4 spellings and IPv6 forms whose embedded IPv4 is blocked/private/loopback
  before resolution (canonical public IPv4-mapped/compatible/translated/6to4
  literals remain allowed).
- SAM pending UDP/STREAM-FORWARD hostname resolution may keep a teardown
  probe on the tail of the control buffer while buffered complete commands
  are parsed; use the probe-read state and `AppendControlRead()` rather than
  blocking all buffered control commands or moving bytes under an active
  read. Keep loopback pipelined CREATE/ADD/FORWARD regression coverage.
- Native mail prefers advertised SMTP AUTH LOGIN and accepts AUTH PLAIN as
  fallback; RCPT 250/251/252 are positive, empty/header-only messages and
  empty subject/body fields are valid on wire, and HTML projection never
  opens links. POP3 is read-only with no DELE or blind retry; zero-byte
  UIDL/size selection and retrieval are valid, and selected UIDLs/sizes are
  rechecked before TOP/RETR. MIME messages use move-only RAII with full
  metadata/body/attachment/protected-wire wipe on move/destruction and
  display-safe labels (safe RFC 2231 continuations are display-only;
  PGP/MIME security leaves never become exportable attachments). Native IRC `USER`
  normalization follows Java (`hostname`/`localhost`/`*` servername and
  realname after the last colon); Java IRC filters and tunnel examples must
  remain aligned with native DCC/XDCC refusal. OTR remains OTRv3 via libotr
  4.1.1+ and never claims OTRv4/group/post-quantum parity; PGP/MIME
  security leaves remain non-exportable. All mixed SusiMail/IRC/OTR/PGP
  rows in the interoperability matrix are specification-only until an
  authorized exact-revision run records artifacts.

## Do not

- Do not compile, configure, build, run CTest, interop scripts, Java peers,
  project scripts, validators or compiler `-fsyntax-only` locally. Prepare
  compile-free checks for manual-only CI and use only static source inspection
  and read-only Git checks locally.
- Do not touch the public I2P network from tests or examples.
- Do not change I2P wire/persisted formats without a specification reference
  and migration/compatibility test.
- Do not claim “fully compatible” from a fixture pass or a source comparison.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

- Add valid and malformed vectors under `tests/interop/vectors/` with `.hex`
  and `.case.json` provenance.
- Register or extend the `interop-static` check; use the pinned-reference job
  only when a read-only checkout is supplied.
- Add focused C++ tests under `tests/` with `i2p`/`interop`/`security` labels.
- Prepare a controlled Java/C++ differential procedure without public-network
  access; retain its evidence separately from static review.
- Do not mark an interoperability row validated until the manual job passes.

## Tracking

Use the `NET`/A or client area, plus `PARITY-*` rows where applicable. Record
Java reference, C++ files, difference verdict, fix, fixtures and pending
dynamic validation. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [Wire review and differential matrix](references/wire-review.md)
- [Interoperability audit](../../audits/interoperability/INTEROPERABILITY.md)
- [Feature parity](../../../.agents/audits/feature-parity/FEATURE-PARITY.md)
- [Global policy](../../../AGENTS.md)

Verify the pinned named reference tag directly. Resolve historical Java
citations from committed blobs with Git replacement objects disabled.
Checkout cleanliness is a separate gate and does not identify the source
bytes used for provenance. The metadata check is not a peer test.

Check operator peer testing at admission, transport dispatch and each
staggered send. Offline transitions must suppress pending probes.
Distinguish the last IGD operation from per-family router status,
advertised MTU and the last attempted test. None proves a live mapping.

- Separate SessionCreated reconnect offers from Retry and relay token
  admission. Compare the handshake clock in milliseconds with token
  expiry in seconds only after conversion. Check remaining room after
  the hybrid frame, address and optional relay tag before minting.

- In SSU2 byte-window traces distinguish bytes first acknowledged
  on the current path from packet counts, duplicate ACKs and retries.
  Capture the first unsent sequence before retransmitting a loss flight.
  Keep default activation pending comparative latency and fairness data.

- `NetDb::FindLeaseSet()` returns base `LeaseSet`; published-state checks
  through base pointers require the virtual `IsPublic()` contract (LS1
  true, LeaseSet2 override from its flag). Derived LeaseSet2 updates clear
  leases through the protected `UpdateLeasesBegin()`/`UpdateLeasesEnd()`
  lifecycle rather than the base private container. Keep SAM and other
  `GetService()` bindings by reference because `io_context` is
  non-copyable.

- `LocalRouterInfo` needs `RouterInfo::CloneAddresses()` and
  `InstallAddresses()` to stay protected; the single-address `CloneAddress`
  helper remains private. Reseed proxy CONNECT chunks use the socket's
  member `async_read_some`, not a free `boost::asio::async_read_some`.
  RouterInfo artifact identity-length locals must be mutable before they
  are validated and hashed.
- A clove of a garlic received directly from an authenticated transport
  inherits that outer peer and session through `RouterContext`; a clove of
  tunnel-delivered garlic must never gain netDb reply authority. Nested
  garlic cloves (type 11) are rejected in every clove delivery path,
  including ECIES tunnel forwarding and tagged-garlic payloads, and the
  generic clove allow-list excludes the type as documented hardening
  diverging from Java 2.14.1. Do not re-enable nested cloves without a
  replacement recursion bound and behavioral tests. Non-floodfill store
  acknowledgements and search replies return the RouterInfo go-away only
  after structural DatabaseStore validation, when visible and not storing
  our own key. Compare both directions with Java 2.14.1 before claiming
  wire parity.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity implementation log.
-->

# Implementation log

Record implementation increments by proposal identifier, commit and
affected surface. Static implementation is distinct from validation;
see [validation.md](validation.md) for CI evidence.

## December 31, 2026 reconciliation snapshot

Current committed history reaches HEAD
`ccf8b97d2b2de8959c9174c1c4903334d33223b3` (1850 commits, equal to
`origin/main`) through `de65aa36d`, `d968bb0f3`, `aa8c42e0c`, `7cc373267`,
`6a2e6d762` (UI/branding), `5009f5ac6` (Snark static parsing), `6de706c2a`
(SEC-4503 TLS credentials), `d3a176029` (SU3 DSA-SHA1) and `ccf8b97d2`
(test namespace compile fixes). Earlier entries below that say "No commit
SHA exists for this uncommitted worktree" describe historical snapshots
whose content is now included in that committed series; the current
worktree is a dirty unpublished descendant whose final reconciliation
snapshot has 212 paths (211 tracked modifications plus one untracked Android
test; concurrent writers may still have been finishing when counted, so
recheck `git status`).

Current dirty static increments (all Implemented / static or Partially
implemented / static, Pending CI compilation and Pending CI tests; no commit
SHA for the dirty edits): Snark static checker helper/deref and harness
owner/gid/README fixes (REG-0489/REG-0490); SEC-4503 const `X509_NAME` test
fix (REG-0491); SU3 DSA-SHA1 committed `d3a176029` (REG-0492); test
namespace fixes committed `ccf8b97d2` (REG-0493); clove/I2NP/RouterInfo/
NetDb lookup parity (REG-0494/0495/0498/0503); AddressBook signed ordinary
properties and persistence (REG-0496); Android internal-first data-dir
migration/validation/locking/status (REG-0497); HTTP proxy local pages/
status/b32/supercookie/auth (REG-0499); Linux supervisor network
namespace/cgroup env wiring (REG-0500); TUI semantic commands/scopes/
keymap/secret history (REG-0501); I2PControl JSON-RPC Host/IDs/Null/Token
parity (REG-0502); mail zero-byte/empty/full MIME wipe/display safety
(REG-0504/0512); Streaming/Datagram UTF-16 ordered options and MTU bounds
(REG-0505/0512); I2PTunnel Java config parity and delayOpen lifecycle
(REG-0507); Windows desktop orderly session shutdown (REG-0508); static
package Recommends (REG-0509); Android inverse-audit port normalization/
reseed/final lock-fd-tombstone-selection fixes (REG-0510); RouterInfo
diagnostic accessor and NetDb final test/review fixes (REG-0511); final
integration scan fixes for HTTP interop native 503 expectations, I2PTunnel
authenticated/unauthenticated compression fixtures and RouterInfo legacy
NTCP2 IPv4 fallback (REG-0513); and docs/skills/tracking synchronization
with inverse-audit boundary records (REG-0506/0512). Prepared validation
rows are VALIDATION-4515 through VALIDATION-4535; existing CI run
`52887020976` on `ccf8b97d2` is failure evidence only (Snark static deref
and I2PControl test const compile, both fixed uncommitted). Parity register
snapshot: 153 features, 385 proposal rows / 264 unique IDs / 19 batches,
88 test rows; `data/regressions.tsv` remains historical through REG-0043
with markdown BUILD-REGRESSIONS holding REG-0435–REG-0513.

## 2026-12-23 baseline

The preceding packaging and parity continuation is recorded in
`PROGRESS.md`, `.agents/audits/feature-parity/FEATURE-PARITY.md` and the `native-2026-12-21` /
`new-2026-12-23` proposal batches. It includes Android first-run setup
policy and torrent-intent handling, SSU2 PeerTest block filtering and
forced-firewall status preservation, legacy netDb TUI listing repair,
tracker tier accuracy in torrent RPC snapshots, and the full
multi-distribution packaging and CI-contract work.

## Active program

Implementation advances are added here with:

- proposal and feature IDs;
- commit SHA;
- changed components and interfaces;
- regression tests prepared;
- static risks and pending validation lanes.

Historical static batch (`parity-2026-12-24`, proposals
`PROP-2001`, `PROP-2037`, `PROP-2040`, `PROP-2046`..`PROP-2057`; features
`FEAT-0001`, `FEAT-0004`, `FEAT-0005`, `FEAT-0006`, `FEAT-0012`,
`FEAT-0113`, `FEAT-0222`, `FEAT-0231`, `FEAT-0232`, `FEAT-0234`,
`FEAT-0235`, `FEAT-0243`, `FEAT-0244`, `FEAT-0272`, `FEAT-0320`,
`FEAT-0340`, `FEAT-0343`, `FEAT-0348`..`FEAT-0350`): interoperability
harnesses, wire/version alignment, I2PControl, address-book fail-closed
and comments, HostLookup timeout, garlic/tunnel options, reseed trust
split, compact dates and bounded I2PSnark tracker/peer/BEP9 rules. See
`.agents/audits/feature-parity/FEATURE-PARITY.md` and `PROGRESS.md` for exact components and
prepared tests. No commit SHA existed for that historical worktree batch;
it was later included in the committed series through `ccf8b97d2` and
remains Implemented / static, Pending CI compilation and Pending CI tests.

## 2026-12-25 static completion continuation

Status: Implemented / static; Pending CI compilation; Pending CI tests.
Historical snapshot: no commit SHA existed for that worktree continuation,
which is now included in the committed series through `ccf8b97d2`; the
current dirty descendant is disclosed at the top.

- Proposal batch `static-2026-12-25`: status/note transitions for
  `PROP-2018`, `PROP-2025`, `PROP-2034`, `PROP-2040`, `PROP-2049`,
  `PROP-2050`, `PROP-2051`, `PROP-2056`, `PROP-2057`; new
  `PROP-2058`..`PROP-2068`. `CRY-237` is Implemented / static with
  residual compatibility-holder caveats. Feature rows updated:
  `FEAT-0009`, `FEAT-0011`, `FEAT-0012`, `FEAT-0103`, `FEAT-0104`,
  `FEAT-0107`, `FEAT-0111`, `FEAT-0231`, `FEAT-0232`, `FEAT-0234`,
  `FEAT-0235`, `FEAT-0243`, `FEAT-0262`, `FEAT-0321`, `FEAT-0328`,
  `FEAT-0337`, `FEAT-0343`, `FEAT-0346`.
- Components: I2PControl credential artifact
  (`daemon/I2PControlCredential.h`, `daemon/I2PControl.*`,
  `privsep/DataStorage.cpp`, `libi2pd/PersistentStorage.*`),
  address-book verified TLS/redirects (`libi2pd_client/AddressBook.*`,
  `BoostStream.h`), I2CP status/ACK delivery (`libi2pd_client/I2CP.*`,
  `libi2pd/ECIESX25519AEADRatchetSession.*`), typed live configuration
  (`libi2pd/TuiProtocol.h`, `daemon/TuiServerCommon.*`, `tui/main.cpp`),
  `SecureBytes` capacity cleansing (`libi2pd/SecureBytes.h`,
  `Identity.*`, `CryptoKey.*`, `Destination.*`), I2PSnark tracker/BEP 15
  deadlines, BEP 9 peer ceiling, Android `TORRENT-CREATE-V1`/cancel UI
  and `TorrentsTunnel` initialization disk/service split, HTTP
  server-tunnel keep-alive/pipelining (`I2PTunnelHTTP.h`/
  `I2PTunnel.*`), Streaming destination access/blacklist/`limitAction`,
  ratchet inbound NEXT_KEY guard, IPC protocol v7 delegated router
  storage reads and signer worker reap (`privsep/*`,
  `RouterStorage.*`, `RouterSigner.*`, `Daemon.cpp`,
  `RouterContext.cpp`), reseed anchors/default URL, tunnel quantity
  clamping, NTCP2 Yggdrasil admission and SSU2 non-creating profile
  snapshot.
- Prepared tests: new `test-i2pcontrol-credential`,
  `test-addressbook-subscription-tls`,
  `test-addressbook-subscription-redirects`,
  `test-i2ptunnel-server-http`, `test-secure-bytes`,
  `test-tui-live-config`, `test-i2cp-delivery-status`; extended
  `test-i2pcontrol-parity`, `test-i2ptunnel-http`,
  `test-addressbook-subscription-cadence`,
  `test-streaming-limitaction`, `test-eciesx25519-ratchet-session`,
  `test-ratchet-tag-publication`, `test-privsep-protocol`,
  `test-datastorage-{client,worker,protocol}`, `test-router-storage`,
  `test-artifact-storage`, `test-routercontext-update-race`,
  `test-torrents-admission`, `test-torrents-security`,
  `test-torrents-engine-interop`, `test-torrents-verify-parity`,
  `test-torrent-bencode`, `test-tui-protocol`, `test-su3-bounds`,
  `test-tunnelpool-build-backoff`, `test-ntcp2-handshake-bounds`,
  `test-router-profile-race`, `test-i2cp-blinding-info`,
  `test-i2cp-session-lifecycle` and Android `TorrentControlTest`.
  `tests/check-control-security.cmake` pins the new source contracts;
  `tests/check-ci-runtime-contracts.cmake` was not changed in this
  worktree increment (it is included by the control-security checker).
- Upstream/Java reference: stable target remains Java 2.14.1; Java
  master `c594169` and upstream `openssl` range `af5ec421..711b026c`
  were reviewed read-only with `528eb669` already implemented locally;
  no source import, merge or dynamic comparison is claimed.

No feature row is promoted to `EQUIVALENT` or `VALIDATED` until its
dynamic evidence is linked in `validation.md`; historical uncommitted
snapshots in the sections below are now included in the committed series
through `ccf8b97d2` except the current dirty descendant disclosed above.

## 2026-12-25b static continuation

Status: Implemented / partially implemented static; Pending CI
compilation; Pending CI tests. Historical snapshot (now committed through
`ccf8b97d2`): proposal batch `static-2026-12-25b`
updates `PROP-2002` (bounded Sybil analyzer/service/TUI, PARTIAL),
`PROP-2007` (destination negative cache, IMPLEMENTED), `PROP-2019`
(runtime service lifecycle, PARTIAL), and `PROP-2026` (Identicon/RandomArt
library, PARTIAL); test rows `TEST-2044`..`TEST-2048` are prepared.
Feature rows `FEAT-0110`, `FEAT-0329`, `FEAT-0265`, `FEAT-0322` and
`FEAT-0106` were updated with honest partial notes. No commit SHA exists
for this local batch; manual CI, Android UI, profile/persistence Sybil
residuals, reverse blind cache (`PROP-2005`) and LeaseSet receipt state
(`PROP-2006`) remain open.

## 2026-12-25d static continuation

Status: Implemented / partially implemented static; Pending CI
compilation; Pending CI tests. Historical snapshot (now committed through
`ccf8b97d2`): proposal batch `static-2026-12-25d`
records `PROP-2069` (upstream decaying peer rates, IMPLEMENTED),
`PROP-2015` (torrent creation metadata and automatic date, IMPLEMENTED
with web-seed residual), `PROP-2002` partial (profile scoring inputs and
exact-address blocking), `PROP-2006` partial (I2CP local LeaseSet request
receipts), `PROP-2024` partial (bounded conflict sidecar plus typed
TUI/IPC reconciliation) and `PROP-2005` partial (bounded BlindCache core).
Test rows `TEST-2050`..`TEST-2058` are prepared/extended. Source
contracts and skills were synchronized. No current-worktree dynamic
validation exists; remaining residuals stay explicit in
[remaining-work.md](remaining-work.md) and [TODO.md](../../tracking/TODO.md).

NetDb/Destination/I2CP blind-cache integration was subsequently completed
in the same static continuation (`PROP-2005` partial, `TEST-2059`):
NetDb owns the shared cache with lazy UTC rollover/prune; I2CP
BlindingInfo uses it; encrypted LeaseSet2 cache decryption installs inner
destination entries in NetDb/Destination; destination-bearing cache
entries forward send lookups. Java `router.blindcache.dat` persistence
and explicit empty-secret marker remain open; b33 default entries and cached-destination HostReply shortcut are wired. No dynamic validation exists.

## December 25e static batch (historical snapshot; now committed through `ccf8b97d2`)

The `static-2026-12-25e` rows record completion of creation web seeds
(`PROP-2015`), Android conflict presentation (`PROP-2024`), blind-cache
marker/wire-type/codec (`PROP-2005` partial), LeaseSet receipts and
destination cap (`PROP-2006` partial), Sybil persistence/protocol v8/daemon
controls (`PROP-2002` partial), TUI/Android identity visual aids
(`PROP-2026`), future-master RouterInfo lookup gating (`PROP-2070`) and
pending SSU2 firewall keepalive (`PROP-2071`). All are static; dynamic
validation awaits supervisor approval.

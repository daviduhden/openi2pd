<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity continuation.
-->

# Continuation state

## REL-420 — Release preparation

The [4.2.0 checklist](../../docs/releases/RELEASE-CHECKLIST.md) records the
campaign. Review committed main separately from local proxy changes.
The tunnel matrix uses the existing HTTP, SOCKS and client section
types. The new job requires isolated Linux networking and both OpenSSL
majors. No 4.2.0 runtime evidence is available.

## December 26 follow-up through 7a06bd20

On 2026-12-26 both i2pgit and the GitHub mirror resolved stable
`i2p-2.14.1` (2026-11-04) to the commit below. The separate read-only
reference clone at `/var/tmp/openi2pd-ref-fd7241f7f` used the existing
GitHub checkout after a fresh network clone exhausted its temporary
quota. Read Java objects by commit. No Java build ran.

| Area | Static change | Next evidence |
|---|---|---|
| DB-DEC26 | TunnelConfig, I2NPProtocol, NetDb, NetDbRequests and vector-peer share nonzero tunnel semantics. Store sizing accounts for headers. | test-tunnel-build-records, test-netdb-lookup-wire-bounds and swapped floodfill roles |
| LS-DEC26 | Destination and I2CP retain lookup credentials in SecureBytes | test-blind-cache, test-i2cp-blinding-info and test-leaseset-encrypted-freshness under sanitizers |
| AND-DEC26 | RuntimeAdminPolicyTest follows the four JNI rows and parser cap | Android JVM suite |
| SNARK-009 | TorrentSafStorage fences uncertain mappings. SafPayload limits operations to owned IDs. | TorrentSafStorageTest, source mutations and real provider recovery |
| BREW-DEC26 | Homebrew verification captures the installed image and probe status | Diagnose recurrent ARM64 exit 132 before closing |

These are static changes. See [pending approvals](../tracking/PENDING-VALIDATIONS.md).
The preexisting proxy and tunnel work remains outside this snapshot.
Continue with live-equivalent synthetic delivery fixtures, SAF recovery
after process death and the [remaining work](../audits/parity/remaining-work.md).

## Objective

Reach verified native functional equivalence with stable I2P Java
(2.14.1) while preserving openi2pd's C++23, multiprocess isolation,
OpenBSD/Linux/Windows/Android architecture, native TUI, no-web-console
policy and no-desktop-JVM rule.

## Reference

- Stable comparison target: Java `i2p-2.14.1`, peeled commit
  `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`; clone at
  `/tmp/opencode/i2p-java-2.14.1` during this analysis. Java 2.14.1
  remains the latest stable release and the only accepted parity target.
- Java master `c594169` was reviewed read-only as a future/experimental
  reference only (including future reseed trust-anchor and default
  source updates); it is not the comparison target, is not vendored or
  built, and does not establish 2.14.1 parity or dynamic evidence.
- Latest stable openi2pd release remains 4.1.0 (no release/tag change
  authorized here). Java 2.14.1 publishes I2P API/netdb version `0.9.71`;
  the current worktree `libi2pd/version.h` advertises `0.9.71` on
  network ID 2, while historical 4.1.0 artifacts used `0.9.70`.
  Historical 4.1.0 used IPC protocol 6. Version 7 added fixed router
  file reads. Version 8 adds Sybil report listing and retains earlier
  frame limits by version.
- Upstream i2pd `openssl` reviewed range:
  `af5ec421baad000ac53c080e4f651529c3c81f05` through
  `faa91061690f7f404bc018d1d5c02379f6a3b83f` (read-only); `e44dd08`
  (decaying peer transfer rates) is adopted statically with actual-length
  accounting and `528eb669` is already implemented locally. The
  remaining commits have per-commit dispositions in
  [upstream-sync.md](../audits/upstream-sync.md). No merge, cherry-pick,
  source import or dynamic upstream comparison is claimed.

## Current baseline

- Main branch before this program's parity commits: `e182b2f72`.
- The packaging/Android/TUI/SSU2 continuation is committed separately in
  early parity-program commits on `main`; see `git log`.
- Historical manual matrix evidence remains separate: the default matrix
  passed on `main@79cf34a95` (2026-12-24), the final production candidate
  `b41a608d2c85f58bcd3e20dc5fdf95b8a77978ac` passed the complete manual
  matrix on 2026-12-25 (including the opt-in mixed Java/native OpenSSL
  3.x/4.x jobs), and `129e44979262a5e8ea6bc9760df0878f53fffce0`
  corrected only the Arch/Artix CI helper and packaging metadata and
  passed its fresh packaging/validation/agent/security/metadata runs.
  None of that historical evidence validates the current uncommitted
  worktree. The published 4.1.0 tag/release remains historical validated
  evidence, not a new release.
- Structured register after the 2026-12-25b static continuation:
  138 features, 253 unique proposals in 357 batch rows (combined batch
  status: PARTIAL 220, IMPLEMENTED 91, DISCOVERED 46). Data files:
  `.agents/audits/feature-parity/data/{features,proposals,tests,regressions}.tsv`.
  All current-worktree implementation, feature and prepared-test rows
  remain Implemented / static, Pending CI compilation and Pending CI
  tests; prepared tests are not executed evidence.

## Active fronts

The December 24 static continuation integrated RSA, secret-blinded b33,
I2PControl, address-book IDN/cadence, router/tunnel/netDb/transport,
SOCKS/SAM/Streaming/IRC/datagram, I2PSnark tracker/peer/DHT fixes, static
audit hardening (`PROP-2045`) and multi-distribution packaging remediation.

The December 24 interoperability-harness and wire-parity follow-up
(`PROP-2001`, `PROP-2037`, `PROP-2046`..`PROP-2057`) added the
`interop-vector-peer` parser harness, bidirectional Java/native signed
destination verification with strict RSA DigestInfo default, the opt-in
`java_mixed_interop` manual job, and small Java alignment fixes. Historical
tracking corrections: `Signer::Sign` is fallible (`bool` plus
`SignVerified`), LeaseSet2 self-verification exists, and `I2P-016`
client MetaLeaseSet resolution is not a Java 2.14.1 gap.

The December 25 static completion continuation (`static-2026-12-25`
proposal batch; all still Implemented / static, Pending CI compilation
and Pending CI tests) completes the previous residual list:

- `PROP-2018`: native I2PControl hashed credential artifact
  (`openi2pd-i2pcontrol-v1` PBKDF2-HMAC-SHA256, fresh CSPRNG salt,
  bounded iterations, canonical LF record, legacy migration only while
  absent, constant-time verify, token invalidation, `SettingsSaved`,
  fail-closed ambiguous-write lock, delegated artifact kind 14/class 21
  with `I2P0` absence marker). Deliberately not byte-compatible with
  Java `I2PControl.conf` bcrypt.
- `PROP-2040`: verified HTTPS subscription fetching (TLS 1.2 minimum,
  mandatory peer verification, required system trust plus optional
  bounded `certificates/ssl` anchors, SNI/hostname checks), at most five
  I2P-only redirects without HTTPS downgrade, original-identity metadata
  and no CRL processing; stricter than Java 2.14.1, which does not
  perform verified `.i2p` HTTPS itself.
- `PROP-2034`: I2CP full status table 0..23, `reliability=none`
  suppression, bounded 256 pending-delivery table with CSPRNG tokens and
  generation/nonce fencing, ElGamal DeliveryStatus and ECIES/ratchet ACK
  token correlation, local/loopback statuses and single settlement/timeout.
- `PROP-2025`: typed `CONFIG-PREVIEW`/`ADMIN CONFIG-APPLY` 30-second
  single-use CSPRNG ticket bound to queue generation, revision and
  observed value; `live`/`restart-required` actions; live delegation only
  for bandwidth/share/notransit/loglevel; no generic config writer or
  file mutation.
- `CRY-237`: `SecureBytes` full-capacity wipe for B33 offline keys,
  `PrivateKeys`, `LocalEncryptionKey` and `Destination` leaseSetSecret;
  residual compatibility `std::string`/`std::vector` holders remain in
  `I2CP.h`, the `ParseLeaseSetSecretOption` string overload and
  `tools/common` secret helpers.
- `PROP-2058`/`PROP-2059`: tracker HTTP phase deadlines and BEP 15
  retransmission budgets; distinct 1,638,400-byte BEP 9 peer metadata
  ceiling versus local 8 MiB metainfo.
- `PROP-2060`: Android private-root `TORRENT-CREATE-V1` options and
  engine `TORRENT-CREATE-CANCEL`/creation progress UI.
- `PROP-2061`: HTTP server-tunnel keep-alive and pipelined second-request
  policy through `I2PHTTPServerSession` with per-request policy/headers
  and strict framing; no raw pipeline forwarding.
- `PROP-2062`: Streaming per-destination access/blacklist and
  `limitAction` options plus router-wide immutable startup blacklist.
- `PROP-2063`: ratchet inbound NEXT_KEY current/pending tagset guard,
  128 consumed-tag floor, first-tag promotion and 30 s non-extending
  previous-tagset expiry.
- `PROP-2064`: delegated fixed router-storage reads over IPC protocol v7
  (`RouterStorageReadRequest` 46/`Reply` 47, fixed ids, 32 KiB cap,
  generation echo, absence/failure scrubbing) and bounded signer worker
  retirement/disown/cleanse with delegated-storage fail-closed guard.
- `PROP-2065`: `TorrentsTunnel::InitTorrentFiles` disk observation plan
  and service-thread commit split with generation/live-instance checks
  and a single capacity gate.
- `PROP-2066`: reviewed Java master reseed trust anchors
  (`operator_at_tidepeers.org.crt`, renewed
  `creativecowpat_at_mail.i2p.crt`) and `https://reseed.tidepeers.org/`
  default source plus OpenBSD PLIST entry.
- `PROP-2067`: upstream `openssl` `af5ec421..711b026c` review recorded;
  `528eb669` already implemented locally, no source import claimed.
- `PROP-2068`: tunnel constructor quantity clamp 1..16 and non-positive
  `Reconfigure` rejection, NTCP2 Yggdrasil `0200::/7` full `/128`
  admission key, SSU2 non-creating profile snapshot for failed endpoints.

Prepared tests include new `test-i2pcontrol-credential`,
`test-addressbook-subscription-tls`,
`test-addressbook-subscription-redirects`,
`test-i2ptunnel-server-http`, `test-secure-bytes`,
`test-tui-live-config`, `test-i2cp-delivery-status` and extended
protocol/storage/ratchet/streaming/torrent/address-book/TUI/Android
targets; `tests/check-control-security.cmake` pins the new source
contracts. Tracking/parity documentation and registers were synchronized
to this state (`TODO.md`, `ROADMAP.md`, `PROGRESS.md`, `CHANGELOG.md`,
`.agents/audits/feature-parity/FEATURE-PARITY.md`, `.agents/audits/interoperability/INTEROPERABILITY.md`, `.agents/audits/feature-parity/**`);
this is documentation synchronization, not validation.

The December 25b static continuation (`static-2026-12-25b`, 4 transition
rows and `TEST-2044`..`TEST-2048`) adds the bounded native Sybil v1
analyzer/service/typed admin/TUI path and opt-in timed hash bans
(`PROP-2002`, PARTIAL with profile/persistence/Android residuals),
destination negative cache and I2CP bad-destination classification
(`PROP-2007`, IMPLEMENTED), runtime typed service lifecycle for
SAM/BOB/I2CP/I2PControl plus TUI toggle and additive SERVICES rows
(`PROP-2019`, PARTIAL with Android pending), and the pure deterministic
Identicon/RandomArt renderer library with MIT/OpenSSH provenance
(`PROP-2026`, PARTIAL with TUI/Android presentation pending). It also
closes the BEP 10 temporary `string_view` and registered streaming
fixture lifetime regressions and the Windows missing-parent credential
absence path. All remain Implemented / static, Pending CI compilation and
Pending CI tests; the current matrix is not yet validated on this
worktree.

The `static-2026-12-25c` Android follow-up (`PROP-2019` now
IMPLEMENTED; `PROP-2002` remains PARTIAL) extends the closed `TUNNEL_ADMIN`
JNI action set with `runtime-services`, `service-set`, `sybil` and
`sybil-run`, bounded Android parsers/row caps and confirmed service/Sybil
controls in `RuntimeAdminFragment`, four localized catalogs and
`RuntimeAdminPolicyTest` coverage. Android JVM/device validation remains
pending.

## Next concrete tasks

1. When the coordinator authorizes it, commit the integrated worktree in
   coherent English commits, push `main`, and dispatch the affected
   manual Linux/OpenSSL 3.x/4.x/OpenBSD/Windows/Android/Validation/
   Packaging/Fedora/Debian-derivatives/Arch-Artix/AppArmor/Homebrew/
   metadata workflows; triage only fresh run evidence on that exact
   commit. Include opt-in `java_mixed_interop`/device/signing/enforcing
   lanes only when explicitly authorized. Manual Agent Knowledge/
   Validation lanes must cover the repository changes and 19-skill
   coordination checker on the committed HEAD.
2. Continue open implementation work only after the current static batch
   is validated or explicitly prioritized differently: `PROP-2002`
   Sybil analysis, `PROP-2005`/`PROP-2006`/`PROP-2007` client blind/
   negative-cache and LeaseSet receipt separation, `PROP-2010`/`PROP-2023`
   SusiMail capabilities, `PROP-2015` creation metadata,
   `PROP-2016` deferred rekey actions, `PROP-2019` service lifecycle,
   `PROP-2024` conflict view, `PROP-2026` native Identicon/RandomArt,
   deliberate non-goal/policy decisions `PROP-2011`/`PROP-2012`/
   `PROP-2028`, I2PSnark durable magnets/BEP 12/endgame/bandwidth,
   `NET-172`/`SEC-025` residuals, Android UI/device/SAF checks, and
   global network/router/verifier privilege separation with a
   write-denying core policy.
3. Continue Java differential fixtures and manual validation for RSA,
   secret-blinded b33, I2PControl credential migration, I2CP status/ACK,
   address-book TLS/redirects, HTTP server tunnels, Streaming access
   controls, ratchet NEXT_KEY, tracker/BEP 9 and protocol v7 delegation;
   never equate source-contract tests with live interoperability.
4. Keep evaluating global privilege separation, Android device/UI,
   SELinux/AppArmor enforcing, service starts and package runtime
   evidence; historical `79cf34a95`, `b41a608d2` and `129e44979` runs do
   not validate the current worktree.
5. Keep reviewing newer Java master (future/experimental only) and
   upstream `openssl` commits after `711b026c`; record per-commit
   dispositions in `docs/upstream-sync.md` without merging or
   cherry-picking blindly.

## Constraints

- No local C++/Java/CMake/package/SELinux compilation or test runs;
  static work and read-only text/TSV sanity checks only.
- The active static-development program has explicit user authorization
  for commits and `main` push to the fork; it still forbids local
  compilation/tests/workflows, releases, tags, version branches and
  destructive Git operations. Manual workflow dispatch and validation
  remain supervisor-only.
- Use only the configured Git identity; no agent attribution or
  co-author trailers.
- Never discard existing worktree changes; preserve historical validated
  evidence, append-only proposal IDs/rows and resolved regression
  history.
- Manual workflows remain manual-only; never claim compilation, tests or
  interoperability from static inspection.

## December 25d static continuation handoff

The active continuation added static slices for upstream decaying peer
rates (`PROP-2069`), torrent creation metadata/V2/TUI/Android/SAF
(`PROP-2015`), Sybil profile inputs and exact-address bans (`PROP-2002`
partial), generation-fenced I2CP LeaseSet request receipts (`PROP-2006`
partial), address-book conflict sidecar plus typed TUI/IPC resolution
(`PROP-2024` partial) and bounded BlindCache core (`PROP-2005` partial).
The supervisor approval model, pending validation register, validation
matrix, regression history index and `docs/interoperability/` topic pages
were added and nav-updated; owning skills and static source pins were
synchronized.

All current-worktree implementation and prepared tests remain
Implemented / partially implemented static, Pending CI compilation and
Pending CI tests. Historical 4.1.0/`79cf34a95`/`b41a608d2`/`129e44979`
evidence is unchanged and does not validate this worktree.

Next static tasks: integrate BlindCache into NetDb/Destination/I2CP and
evaluate persistence; add NetDb LeaseSet receipt/client-sub-DB separation
and legacy I2CP type-21 support; add Sybil persisted Java report/
blocklist compatibility and Android conflict view; complete optional
web-seed creation controls; continue I2PSnark/transport/privilege
separation work. Dynamic validation must be requested from the supervisor
using `.agents/audits/ci/PENDING-VALIDATIONS.md`; no workflow was dispatched or
watched by agents.

Blind-cache integration update: `PROP-2005` now includes shared
NetDb/Destination/I2CP wiring (`TEST-2059`) in addition to the bounded
core module; `router.blindcache.dat` persistence and the explicit
empty-FLAG_SECRET marker remain open, while b33 default entries and
cached-destination HostReply shortcuts are wired.

## December 25e static continuation handoff

The worktree now includes the `static-2026-12-25e` batch (all Implemented /
partially implemented static, Pending CI compilation and Pending CI tests;
no current-worktree dynamic validation):

- `PROP-2015` complete: BEP 19 creation web seeds via `TORRENT-CREATE-V3`,
  TUI V3, Android V3/SAF v1/v2 envelope and JNI `buildTorrentMetadata`
  `webSeeds`; raw `url-list` <=16 KiB, private rejection, single emission/
  preservation, tests prepared.
- `PROP-2024` Android conflict review implemented (closed allowlist/revision
  checks, all-or-nothing parser, confirmed adopt/keep dialogs, four
  catalogs); broader SusiDNS source-book views remain separate.
- `PROP-2005` marker/wire-type/codec slice implemented (empty FLAG_SECRET
  fail-closed, Java 8-field `router.blindcache.dat` codec, `StateRevision`);
  atomic artifact lifecycle remains open.
- `PROP-2006` NetDb/destination receipt separation and destination 750 cap
  implemented; main NetDb pending LeaseSet request index, legacy type-21
  and wire non-ID correlation remain open. Java master `9b12ffe` gate is
  `PROP-2070`.
- `PROP-2002` Sybil persistence complete statically end-to-end: codecs,
  protocol v8 list types 48/49, artifacts 15/16, private classes 22/23,
  daemon `sybil.persistreports`/`retentionhours`/`loadblocklist`/
  `persistblocklist`, stop-gated callbacks, cadence resume, no-DNS
  eligibility/caps, fail-closed merge and retention; UI exposure of
  persisted status and live evidence remain open.
- `PROP-2026` TUI RandomArt and Android Identicon/RandomArt presentation
  implemented with strict `IDENTITY-ART`/`IDENTITY-ICON` payloads, trust
  wording, fallback states and four catalogs.
- `PROP-2071` records the reviewed Java master SSU2 firewall keepalive gap
  (`9e0c78a`) as pending design; stable target remains Java 2.14.1.
- Protocol version is 8; `AGENTS.md`, IPC/process-capability/config/TUI/
  torrent/interoperability docs, parity registers (`static-2026-12-25e`,
  `TEST-2060`..`TEST-2070`) and owning skills are synchronized. Push remains
  pending because GitHub-managed CodeQL default setup is configured
  remotely; validate only through supervisor-approved manual workflows.

## December 26 static parity and hardening continuation (2026-12-26, static)

Status: Implemented / static, Pending CI compilation and Pending CI tests.
No dynamic validation exists for this continuation. Completed static slices:
upstream/Java master ratchet+RouterInfo adaptations (`PROP-2070`); Windows
worker background monitor and explicit Admin/FdPassSend capability rows
(`PROP-2072`); Android JNI process-role admission and isolated SU3 pre-crypto
seccomp (`PROP-2073`); read-only native POP3 listing/MIME header slice
(`PROP-2010`/`PROP-2023`); main NetDb pending LeaseSet lookup index and I2CP
legacy type-21 selection (`PROP-2006`); BlindCache private artifact kind
17/class 24/BLC0 persistence lifecycle (`PROP-2005`); bounded SSU2 firewall
keepalive (`PROP-2071`); per-tunnel layered torrent shaping, ordered/open
tracker policy with tracker-to-DHT propagation and AIMD request pipeline
(`PROP-2074`/`2075`/`2076`); Android SAF v5 broker creation jobs and tiered
v3 envelope/JNI builder (`PROP-2077`); local Gentoo/Nix/NixOS/Guix templates,
Windows contract and blocked FreeBSD/macOS records (`PROP-2078`); static
audit corrections and synchronized AGENTS/skills/docs/checkers/tracking.

Open residuals: main NetDb LeaseSet lookup dispatch callers and per-client
sub-DB; I2CP wire late-response ambiguity; SusiMail cache/folders/deletion/
background checks; daemon-wide torrent bandwidth coordinator and runtime
layered UI; Android device/provider/SAF stall/death/rebind/CheckJNI evidence;
Windows service/AppContainer runtime; Gentoo/Nix/Guix host validation and
Windows installer/upgrade/uninstall evidence; FreeBSD/macOS port; NET-172/
SEC-025 and global privilege separation; full manual CI matrix on the
published commit. Push remains pending because remote CodeQL default setup
is configured; no workflow was dispatched.

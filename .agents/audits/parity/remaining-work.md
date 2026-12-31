<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Functional parity remaining work.
-->

# Remaining work

This list is a prioritized index; the full state is in
`data/proposals.tsv`. Work is not limited to previously registered
items: subagent audits may add new proposals, especially around
applications and administrative operations.

## December 31, 2026 current-front update

The dirty descendant of `ccf8b97d2` (final reconciliation snapshot:
212 paths — 211 tracked modifications plus one untracked Android test;
concurrent writers may still have been finishing when counted) advances several previously open items
statically: AddressBook signed ordinary properties/UTF-16 order/persistence
(STORE-4502), RouterInfo multi-candidate/IPv4-mapped/Yggdrasil selection
and diagnostic accessor (PROTO-4511), NetDb 0x12 structural parse/512
exclusions/ordinary-router cached RI/3 referrals/final test fixes
(PROTO-4511), HTTP proxy `proxy.i2p`/b32/supercookie/credential parity
(SEC-4508), Linux supervisor namespace/cgroup env wiring (HARDEN-4503),
Android internal-first data-dir migration plus inverse-audit port/reseed/
lock fixes (AND-4505), TUI semantic commands/secret history (FEAT-0448),
I2PControl JSON-RPC/Host/ID parity (IPC-4505), mail zero-byte/empty/full
wipe/display (MAIL-4504), Streaming/Datagram UTF-16 ordered options
(PROTO-4512), I2PTunnel Java config parity/delayOpen (PROTO-4513), Windows
desktop session shutdown (CONC-4510), static package Recommends (PKG-4501),
SU3 DSA-SHA1 (CRY-4502), Snark helper/harness checks (SNARK-4503),
final integration scan fixes for HTTP interop 503 expectations, I2PTunnel
compression fixtures and RouterInfo legacy NTCP2 IPv4 fallback (REG-0513)
and inverse-audit boundary records (AUD-4501). Prepared rows
VALIDATION-4515–VALIDATION-4535 are pending authorized CI; existing
run `52887020976` on `ccf8b97d2` is failure evidence only (Snark helper
dereference and `test-i2pcontrol-credential.cpp:128` const `X509_NAME`
compile, fixed uncommitted). Remaining gaps include main lookup dispatch
callers/proposal-154 derived KDF, per-client sub-DB, mixed-role/Java peer
exchange, Android device/SAF/UI, Windows/OpenBSD/FreeBSD/macOS native
evidence, enforcing sandbox and package runtime checks, and full manual
campaign on an exact published descendant.

## P0 blockers

- Run the full manual CI matrix on the next published commit; all
  2026-12-25 worktree changes are Implemented / static, Pending CI
  compilation and Pending CI tests, with no current-revision dynamic
  evidence.
- Live bidirectional hybrid/PQ transcript evidence (PROP-302).
- Signing failure propagation and identity/key validation across
  consumers (PROP-301 and related).

## P1 core protocol and services

- NTCP2 admission/options/socket ownership (PROP-002, PROP-003,
  NET-172).
- SSU2 socket sharing and relay/PeerTest coverage; memory-pool lifetime is
  closed statically by AUDIT-DEC24-03 (shared-state deleters).
- netDb floodfill/go-away/pdrop and stale RouterInfo/LeaseSet gaps
  (PROP-009..012, PROP-408, PROP-1203/1204).
- Tunnel pool diversity/cross-destination coordination and build
  behavior (PROP-006..008, PROP-407).
- I2CP/SAM authentication, deferred delivery, multiplexing and TLS
  (PROP-101..105).
- Streaming overload/limits and datagram options/capacity
  (PROP-106..108, PROP-118/119).
- Address-book signed updates and multi-destination names
  (PROP-110/111).
- Crypto RSA signing/key generation, hybrid transcripts and secret
  blinding (PROP-2003/2004, PROP-302).
- Privilege-separation completion for network/router/verifier and
  remaining persistence authority (PROP-503..510 and related).

## P2 applications and administration

- I2PSnark layered bandwidth/queue/upload slots, endgame/sequential,
  metadata and web-seed/import features (PROP-202..214, 2008/2009/2015).
- I2PTunnel modes/IRC/Streamr and proxy parity (PROP-113..117).
- Native administrative parity for Java console operations, TUI/Android
  diagnostics and configuration (PROP-401..416, 2014/2016/2019/2024).
- SusiMail-equivalent native mail capabilities if retained by stable
  Java distribution (PROP-2010, PROP-2023).
- Non-goal/policy decisions kept explicit: router self-update
  (PROP-2011), address-book blockfile compatibility (PROP-2012) and
  optional peer-bonus/proxy header toggles (PROP-2028).
- Sybil analysis (PROP-2002), reverse blind-data cache (PROP-2005),
  LeaseSet receipt/client sub-DB separation (PROP-2006) and client-side
  destination negative cache (PROP-2007); MetaLeaseSet parsing/serving
  and I2CP status reporting exist and `I2P-016` client resolution is
  dropped as not a Java 2.14.1 gap.
- I2PSnark creation metadata controls (PROP-2015), native Identicon/
  RandomArt renderers (PROP-2026) and durable magnet/session, BEP 12
  tracker tiers, endgame, upload-slot/session bandwidth and live Java
  torrent/peer validation.
- Dynamic evidence remains open for every current-worktree change:
  Linux/OpenSSL 3.x/4.x, Windows, OpenBSD, Android JVM/UI/device,
  Validation/sanitizers/fuzz, packaging, AppArmor/SELinux enforcing,
  service/package runtime and Java-peer differential lanes. Global
  network/router/verifier privilege separation and the core write-denying
  policy remain implementation work, not pending tests.

## P3/P4 user experience, platforms and distribution

- TUI advanced graphs/filters/accessibility and Android/Localization
  completion.
- macOS/FreeBSD portability audits, launchd/rc.d and sandbox prerequisites,
  and Homebrew bottles; static local Gentoo/Portage, Nix/NixOS and GNU Guix
  packaging templates and the Windows installer/upgrade contract are
  **Implemented / static**, **Pending CI compilation** and **Pending CI tests**
  with no distribution publication or support claim; see
  [packaging overview](../../../docs/packaging/README.md) and
  [Windows packaging](../../../docs/packaging/WINDOWS.md).
- Performance benchmarks and long-running recovery evidence.

## Completed static slices (2026-12-25)

I2PControl hashed credential artifact (`PROP-2018`), address-book
verified HTTPS/redirects (`PROP-2040`), I2CP delivery status table and
ACK correlation (`PROP-2034`), typed live-config preview/apply
(`PROP-2025`), `SecureBytes` capacity cleansing with residual
compatibility holders (`CRY-237`), tracker deadlines/BEP 15
retransmission (`PROP-2058`), BEP 9 peer metadata ceiling
(`PROP-2059`), Android creation/cancel UI (`PROP-2060`), HTTP
server-tunnel keep-alive/pipelining (`PROP-2061`), Streaming
per-destination access/`limitAction` (`PROP-2062`), ratchet inbound
NEXT_KEY guard (`PROP-2063`), delegated router-storage reads protocol
v7 and signer reap (`PROP-2064`), torrent initialization disk/service
split (`PROP-2065`), reseed anchor/default URL alignment (`PROP-2066`),
upstream `openssl` review dispositions (`PROP-2067`) and tunnel/NTCP2/
SSU2 alignment (`PROP-2068`). All are Implemented / static, Pending CI
compilation and Pending CI tests; this does not change dynamic status.

## Execution rule

Work continues while technically justified improvements remain. Do not
stop after an inventory or first commit; use subagent audits to discover
new actionable gaps and drive each through implementation, review,
commit, push and manual CI validation. Publication order, commit
authorization and manual workflow dispatch follow root `AGENTS.md` and
the active coordinator authorization.

## December 25d update

Completed or advanced statically (all Pending CI compilation and Pending
CI tests): upstream decaying peer rates (`PROP-2069`), torrent creation
metadata/automatic date across core/TUI/Android/SAF (`PROP-2015`),
Sybil profile facts and exact-address bans (`PROP-2002` partial), I2CP
local LeaseSet request receipts/failure ladder (`PROP-2006` partial),
address-book conflict sidecar plus typed TUI/IPC resolution (`PROP-2024`
partial) and bounded memory-only BlindCache core (`PROP-2005` partial).

Remaining high-priority implementation work:

- Integrate BlindCache into NetDb/Destination/I2CP (reverse encrypted
  LeaseSet decryption and destination-hash mappings) and decide Java
  `router.blindcache.dat` persistence.
- Add NetDb LeaseSet receipt flags/client sub-DB separation and legacy
  I2CP type-21 selection/correlation residuals (`PROP-2006`).
- Add Sybil Java gzip report/`blocklist-sybil.txt` persistence
  compatibility and Android conflict-resolution view (`PROP-2002`/`PROP-2024`).
- Complete optional web-seed creation controls (`PROP-2015`), SusiMail,
  I2PSnark durable magnets/BEP 12/endgame/layered bandwidth, transport
  `NET-172`/`SEC-025`, global privilege separation/core write-denying
  policy and all platform/device/enforcing/package runtime evidence.
- Run the complete supervisor-approved manual matrix; historical runs
  do not validate this worktree.

Blind-cache integration update: NetDb, Destination and I2CP now share the
bounded memory-only BlindCache with lazy UTC rollover, cached encrypted
LeaseSet2 decryption and destination-hash forwarding (`PROP-2005`
partial). Java `router.blindcache.dat` persistence, an explicit
empty-FLAG_SECRET marker, wire blind-type preservation and live vectors
remain open; all other residuals above stand.

## December 25e update

Completed statically in this batch: creation web seeds (`PROP-2015`),
Android conflict view (`PROP-2024`), blind-cache marker/wire-type/codec
(`PROP-2005` partial), LeaseSet receipt separation/destination cap
(`PROP-2006` partial), Sybil persistence/protocol v8/daemon controls
(`PROP-2002` partial), TUI/Android identity presentation (`PROP-2026`), and
future-master RouterInfo lookup gate (`PROP-2070`). Remaining priorities:
atomic `router.blindcache.dat` lifecycle; main NetDb LeaseSet request index,
type-21 and wire non-ID correlation; UI exposure of persisted Sybil state and
live storage/scheduling; Android device/UI/JNI evidence; SSU2 firewall
keepalive (`PROP-2071`); SusiMail; I2PSnark durable magnets/BEP 12/endgame/
layered bandwidth; `NET-172`/`SEC-025`; global privilege separation; and the
full new manual CI matrix.

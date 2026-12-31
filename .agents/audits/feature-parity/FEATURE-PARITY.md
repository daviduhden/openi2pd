<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: FEATURE-PARITY.

Documents project documentation.

-->

# I2P Java functional parity matrix

## Recent static corrections

The development tree also carries static corrections pending CI in
[BUILD-REGRESSIONS](../build-regressions/BUILD-REGRESSIONS.md): destination listeners registered
before start now activate the LeaseSet service, direct-garlic cloves retain
sender-bound netDb authority, non-floodfill go-away RouterInfo replies are
restored, SSU2 and tunnel-test provider failures fail closed per packet or
job, TUI administrative receipts accept only their own fields, Android
autostart stays usable during configuration loading, PGP/MIME enforces one
32-part tree budget, Windows private reads pin the data directory and all
ancestors, policy-only Windows worker roles refuse before process creation,
TUI receipts validate accepted/error/unknown/foreign fields, tracker initial
jitter scales in 50-torrent batches, RPC table headers stay aligned and JSON
paths use UTF-8, and experimental Unix port archives retain hidden files
except `.git`. Nested garlic cloves are rejected as a documented hardening
divergence from Java 2.14.1. A subsequent static pass adds real-state RPC
fields and strict `torrent-set` errors, bounded asynchronous SAM/BOB local
hostname resolution, mail contacts/multi-term search/staging recovery,
OTRv3 SMP and IRCv3 tags, Android autostart recovery and localized store
metadata, NixOS exit-75 restart/hardening and the Snark fresh-receiver
harness. The compile/warning, POSIX private-directory and Android setup
passes add REG-0453 through REG-0455; the cumulative feature/security pass
adds REG-0456 through REG-0461; the platform isolation, core
security/privacy and packaging/service review adds REG-0462 through
REG-0464; and the independent static audit follow-up adds REG-0465 through
REG-0480 (torrent RPC/comments/DHT/limits/verification/SAF, interop
harness/registers, TUI/i18n, proxy/SAM/SSU2/LeaseSet/NTCP2/OTR, durability
helper, Android UI/SAF/status, OpenBSD minimal channel policy and
packaging/Windows/upstream alignment); the mail/IRC modernization pass adds
REG-0481 through REG-0484 (SMTP PLAIN/251/252, empty and RFC 2231 MIME,
safe HTML links, PGP leaf exclusion, RAII mail cleansing, IRCv3 extensions,
queued transitions, OTR poll robustness, TUI/Android/UI fixes and
CMake/packaging/interop synchronization); the netDb/LeaseSet/I2CP parity
closure adds REG-0485 (validation-before-claim pending receipts, zero
identity refusal, hidden own-hash isolation, LS1 key binding, Java version
comparator and ASCII-only LS2 properties). The UI/branding series and
current dirty front add REG-0486 through REG-0513 (TUI/Android redesign,
branding/design-system/packaging, Snark helper/harness, SEC-4503 TLS
credentials, SU3 DSA-SHA1, test namespace fixes, clove/I2NP/RouterInfo/
NetDb parity, AddressBook signed ordinary properties, Android internal
data-dir migration and inverse-audit port/reseed/lock fixes, HTTP proxy
parity, Linux supervisor namespace/cgroup, TUI commands/secret history,
I2PControl parity, mail zero-byte/empty/wipe/display, Streaming/Datagram
UTF-16 options, I2PTunnel Java config parity, Windows desktop session
shutdown, static package Recommends, RouterInfo diagnostic/NetDb final
review, final review sweep, final integration scan fixes and docs/skills sync).
Together with the Windows optional-app case and the IMAP/OpenPGP/
documentation work, these map to pending VALIDATION-4504 through
VALIDATION-4514 and VALIDATION-4515 through VALIDATION-4535 (all
`AWAITING_SUPERVISOR_APPROVAL`) in
[PENDING-VALIDATIONS](../ci/PENDING-VALIDATIONS.md), alongside the wider
register and explicit mixed-role/migration scenarios in
[parity validation](validation.md). None of these source corrections
has a green runtime result yet; existing CI run `52887020976` on
`ccf8b97d2` is failure evidence only (Snark static helper dereference and
`test-i2pcontrol-credential.cpp:128` const `X509_NAME` compile, fixed
uncommitted), historical 4.2.0 runs, the older proxy probe detail
`socks-negative reply=2`, and the checked-in 2.13.0 parser corpus do not
validate the current tree or the 2.14.1 target.

See [how features are compared](README.md) and
[communication between implementations](../interoperability/INTEROPERABILITY.md).


## December 31, 2026 current-front static corrections (pending CI)

All rows below are static source corrections pending authorized CI
(REG-0489–REG-0513; VALIDATION-4515–VALIDATION-4535); no runtime, mixed-peer
or device result is claimed. Existing CI run `52887020976` on `ccf8b97d2`
is failure evidence only (Snark static dereference and
`test-i2pcontrol-credential.cpp:128` const `X509_NAME` compile, both fixed
uncommitted); earlier `52883791508` failed compile errors fixed by
`ccf8b97d2`/`5009f5ac6`. Committed series through `ccf8b97d2` (HEAD, 1850
commits, `origin/main`) carries the UI/branding/SEC-4503/SU3-DSA-SHA1/test
fixes; the current dirty descendant carries the remaining rows.

| Area / work package | Current behavior and stale-claim correction | Prepared acceptance |
|---|---|---|
| Snark interop / SNARK-4503 | `5009f5ac6` fixed scenario-row parsing; the dirty worktree dereferences the helper variable name, pins Perl control-socket gid==rgid==egid + Java no-follow owner/mode checks for `lab`/`seed`/`sink`, corrects scenario README to 128 KiB Java-created `bundle` / 256 KiB native-created `bundle` and M metadata (REG-0489/0490), and aligns native HTTP negative interop expectations to 503 (REG-0513). Not Green: run `52887020976` failed `snark-interop-static`. | `snark-interop-static`, `interop-static`, Snark `JJ/JN/NJ/NN` matrix (VALIDATION-4515/4535). |
| I2PControl TLS and JSON-RPC / SEC-4503, IPC-4505 | Provisioned TLS leaves are never replaced; both are validated before use, created only when both absent in direct storage via create-only publication, delegated storage stays read-only, and OpenBSD unveil uses read for existing leaves (commit `6de706c2a`; dirty test fixes const `X509_NAME` compile). Dirty JSON-RPC adds Host DNS-rebinding guard, scalar id/params-kind/null-member envelope parsing, `API:1` in result/error envelopes, required-parameter/password/API ordering, `Token` ignored in iterated handlers, conflicting bandwidth/share-ratio rejection and method catalog constants; final review confirms literal-null vs string `"null"` password handling (REG-0491/0502/0512). | `test-i2pcontrol-credential`, `test-i2pcontrol-json`, `test-i2pcontrol-parity`, `test-i2pcontrol-socket`, `control-security-static` (VALIDATION-4516/4525/4534). |
| SU3 reseed / CRY-4502 | Commit `d3a176029` adds canonical raw r\|\|s DSA-SHA1 SU3 certificate/signature verification with EVP APIs and preserves RSA/ECDSA/EdDSA paths; native/Java `Su3Exchange` covers DSA acceptance and mutation/wrong-key/wrong-digest rejection (REG-0492). | `test-reseed-zip-bounds` + Java `Su3Exchange` (VALIDATION-4517). |
| Clove/I2NP/RouterInfo/NetDb / PROTO-4511 | Destination ECIES/ElGamal cloves preserve validated compact expiration and enclosing tunnel origin; ROUTER cloves deliver locally when targeting the local router, forward via direct/tunnel paths with Java targeted-type allow-list (reject DataMessage/DatabaseLookup/nested garlic, etc.), 20 s minimum forward lifetime and duplicate/stale checks; compact dates use `seconds*1000+500` and `(expiration+500)/1000` saturation; >512 DatabaseLookup exclusions fail closed; RouterInfo parses bounded multi-address candidates, rejects IPv4-mapped/embedded hosts, selects deterministically (`SelectAddress`), excludes Yggdrasil SSU2 from transport selection and adapts NTCP2/SSU2/routerinfo; NetDb structurally parses 0x12 32-byte public key but keeps encrypted reply fail-closed, enforces 512 exclusions, allows fresh cached ordinary-router RI replies like Java 2.14.1 and caps referrals at 3 (REG-0494/0495/0498/0503). Final review adds `GetDiagnosticSSU2V6Address` for diagnostic CLI listing while strict SSU2 selection excludes Yggdrasil, and distinguishes truncated vs parsed 0x12 diagnostics with locked test access/log-capture tests (REG-0511). Stale claims that 0x12 was rejected at parse, ordinary routers never answer cached RI, or RouterInfo uses only one slot are superseded; proposal-154 reply KDF remains open. | clove/I2NP/RouterInfo/SSU2/NTCP2/NetDb fixtures and isolated Java peers (VALIDATION-4519/4533). |
| AddressBook / STORE-4502 | Ordinary property-bearing host entries (including date/expires-only) require canonical signature before merge/conflict, using Java `String.compareTo` UTF-16 order; Java Blockfile per-key 255/per-value 4096 bounds plus native 8 KiB whole-line bound; verified properties are passive model data persisted as bounded `#prop` rows in `entry-sources.txt`, malformed/stale rows pruned on load and no-index pruning avoids creating an index; replacement clears properties (REG-0496). | address-book action/persistence/merge/admin tests (VALIDATION-4520). |
| Android data storage / AND-4505 | Internal-first data directory policy (`DataDirPolicy`): fresh/existing internal selection, bounded legacy external validation/owner checks/synced staging + atomic migration and cleanup-pending fallback, cross-process/process lock, status/path snapshot and localized About worker rendering; external/symlink/non-regular/foreign paths rejected (REG-0497). Inverse-audit fixes normalize router `port` auto/leading-zero/case with display round-trip, correct the bundled reseed comment to local ZIP only, and harden final lock/fd/temp/fsync/tombstone/selection review findings (REG-0510). | Android Java 25 `RouterDataDirPolicyTest`, `RouterConfigStoreTest` + JVM/device suites (VALIDATION-4521/4532). |
| HTTP proxy / SEC-4508 | `proxy.i2p` fixed local replies for `/`, `/add`, `/b32` without lookup/mutation; b32 lookup failure 502/504/400 mapping; single-label clearnet refusal before resolver; 503 status/reason for missing outproxy; `Set-Cookie` supercookie stripping for `i2p`/`b32.i2p`/`i2p.alt`/`b32.i2p.alt`; outproxy credential cleansing; interop negative expectations for native clearnet `192.0.2.1` aligned to native 503 (REG-0513). Stale residual claiming `proxy.i2p` pages are wholly absent is superseded (state-changing actions remain intentionally unsupported) (REG-0499). | proxy/tunnel/auth/URL/SOCKS tests and mixed harness (VALIDATION-4522/4535). |
| Linux supervisor / HARDEN-4503 | Supervisor role requests network namespace in the privileged pre-exec child (best-effort retry), uses a fail-closed bootstrap profile with no Landlock/read-confinement claim and keeps fork/exec/pidfd authority for child replacement, and opts into delegated cgroup v2 limits via all-or-none `OPENI2PD_PRIVSEP_CGROUP` / `_MEMORY_MAX` / `_PIDS_MAX` parsed and applied after capability drop before Landlock/seccomp; malformed/non-cgroup2/traversal fail closed without echoing path/value; cgroup writes are non-transactional on later failure (REG-0500). | Linux sandbox/worker/IPC/storage tests (VALIDATION-4523). |
| TUI / FEAT-0448 | Added semantic Torrent/Service/Directory/Address/Log actions and composite scopes, panel ownership for NetDb trust/access, keymap shortcut hints, Perform-based refresh, projection clearing and full line-editor field/undo/redo/kill-ring wiping on field close/secret/public transitions; final review confirms `CloseTransferDetails` availability and history capacity wiping (REG-0501/0512). | TUI workspace/editor/navigation/console/terminal/pty tests (VALIDATION-4524/4534). |
| Mail / MAIL-4504 | Zero-byte POP3/IMAP/SusiMail messages are valid (selection no longer requires nonzero size); empty subject/body and multipart empty-body separators are wire-valid; move-only `Message::Wipe()` clears all metadata/headers/reply/labels/attachments/protected bytes; shared display-safe mailbox predicate rejects U+2065/leading zero-width units; mail socket path overlap rejected; final review confirms `HeaderBlock`/parameter/parser-staging wiping and move-source cleansing (REG-0504/0512). | mail/POP3/IMAP/MIME/workspace/platform tests (VALIDATION-4526/4534). |
| Streaming/Datagram / PROTO-4512 | Datagram2/3 options parse/serialize in Java `String.compareTo` UTF-16 order with strict complete/ordered/duplicate-free/empty-key checks, Datagram1 rejects nonempty options, zero-length options present as null; Streaming SYN without MAX_PACKET_SIZE defaults peer MTU to 1730 and configured message size below 512 clamps to 512 while >ratchet ceiling is refused; final review confirms atomic parse-failure preservation and malformed UTF-8 replacement tests (REG-0505/0512). | datagram/streaming/NTCP2 fixtures (VALIDATION-4527/4534). |
| I2PTunnel / PROTO-4513 | Java `tunnels.conf` type/field/`option.*` aliases normalize fail-closed with conflict rejection and no value echo; `useSSL`/proxy auth/outproxy/signature/compression/address-helper/`targetForPort.*`/`spoofedHost.*`/`keepalive.i2p` map to native keys with credential/stale-auth fail-closed behavior; DCC opt-in consumed while native DCC/XDCC rejection remains; `delayOpen` limited to exclusive private TCP/IRC client destinations with suspension/resume/rollback/stop and persistent-identity reload handoff (REG-0507); final integration scan corrects authenticated HTTP proxy compression expectations and adds a separate unauthenticated compression-enabled fixture (REG-0513). | `test-tunnel-config-input`, `test-i2ptunnel-targets`, `test-i2ptunnel-stop`, `test-i2ptunnel-http`, mixed tunnel/proxy harness (VALIDATION-4529/4535). |
| Windows desktop shutdown / CONC-4510 | Desktop session end allows `WM_QUERYENDSESSION` and closes once only on committed `WM_ENDSESSION` (`wParam` TRUE), requests immediate daemon shutdown and destroys the owner window on the GUI thread so the entry point runs one ordered `Daemon.stop()`; SCM/service authorization and instance identity preserved (REG-0508). | `test-win32-shutdown-deadline` plus Windows service/desktop manual lanes (VALIDATION-4530). |
| Static packages / PKG-4501 | Static Debian recommends `ca-certificates, logrotate` and static RPM recommends `ca-certificates` with checker pins; router-only packages add no optional provider dependencies (REG-0509). | `check-packaging.cmake` and static package manual host checks (VALIDATION-4531). |
| RouterInfo/NetDb final review / PROTO-4511 | `GetDiagnosticSSU2V6Address` exposes legacy Yggdrasil entries only to `routerinfo` diagnostics while strict SSU2 selection excludes them; NetDb final fixes distinguish truncated vs parsed-but-unimplemented 0x12 diagnostics, lock test throttle/exploratory accessors and add excluded-peer validation/log-capture tests without enabling 0x12 encryption (REG-0511); final integration scan restores legacy host-less/no-port/no-caps NTCP2 IPv4 fallback in `AddressMatchesTransport`/`ComputeAddressTransports` with parser regression (REG-0513). | RouterInfo/NetDb/SSU2/NTCP2/tools fixtures (VALIDATION-4519/4533/4535). |
| Docs/skills/tracking / DOC-4505, AUD-4501 | Counters reconciled to actual TSV (153 features; 385 proposal rows/264 IDs/19 batches; 88 tests), removed-path notes, CodeQL `state=not-configured`, upstream `ad5c5e91` post-2.14.1 disposition, decisions, expanded proxy/netdb/I2PTunnel/Android/TUI/upstream docs and pending validation coverage synchronized; TSV regressions noted as historical through REG-0043; inverse-audit boundaries recorded as intentional and unresolved work not closed (REG-0506/0512), plus final integration scan registration (REG-0513). | Documentation/navigation/skills/workstream checks (VALIDATION-4528/4534/4535). |

## REL-420 scope

The [4.2.0 notes](../../../docs/releases/4.2.0.md) describe native features under
review. Keep Java service parity and live protocol evidence separate.
The mixed proxy job cannot validate Java torrent transfers or all
I2PTunnel options.

## December 26 delivery follow-up

DB-DEC26 aligns flagged DatabaseLookup tunnel validation with Java
2.14.1 and preserves intentional direct DatabaseStore replies.
LS-DEC26 protects credentials during asynchronous lookup. Both remain
Pending CI compilation and Pending CI tests. See the
[netDb comparison](../../../docs/interoperability/netdb.md).

## 4.1.0 stabilization

No parity status advances on a version bump. openi2pd 4.1.0 is a hardening
and stability release on the 4.0.0 baseline, validated by CI on
`ebc9f39c1506e5052de67c0719190cdfd6dcc0fa`; the manual matrix passed all
native suites, scoped Java interoperability lanes and platform builds.
Retain all open parity rows, gaps and acceptance criteria from the 4.0.0
baseline; static hardening does not close a feature gap or establish live
Java interoperability. The pinned comparison target remains Java 2.14.1 at
`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`, with historical 2.13.0/2.14.0
provenance retained. The [4.1.0 readiness register](../../../docs/release/4.1.0-readiness.md)
records the published validation and retained limits; the historical
[4.0.0 readiness register](../../../docs/release/4.0.0-readiness.md) remains the record
for the previous release.

## 4.0.0 stabilization

No parity status advances on a version bump. openi2pd 4.0.0 was published
on December 21, 2026; parity rows remain separate from product release
status. Recheck tunnel failure paths, router publication and lookup
retries, SAM delivery, I2PSnark verification and storage completion,
Android SAF cancellation and TUI input rejection. The
[readiness register](../../../docs/release/4.0.0-readiness.md) records the validated
candidate and retained evidence gaps before expanding support claims.

## Approved Java 2.14.1 proposals

The 92 approved items compare openi2pd at `ffcf472f` with
[Java 2.14.1](https://github.com/i2p/i2p.i2p/tree/a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7).
The initial column describes the audited operation, including the scope
of its control interface. The status tracks the approved work separately.
The dependency column lists integration order by numeric ID. PROP-013
absorbs the duplicate bootstrap finding, so there is no PROP-112.
PROP-503 through PROP-510 are native isolation goals.
See [interoperability evidence](../interoperability/INTEROPERABILITY.md) for reference scope.
All 92 items have changes recorded by ID in PROGRESS.md. Seven are
implemented in the stated static scope. PROP-302 has provider exchange
evidence but lacks end-to-end sessions. The other 84 retain open work
or acceptance criteria. A green build does not close a feature row.

| ID | Operation | Priority | Initial | Integrate after | Status |
|---|---|---|---|---|---|
| PROP-001 | Report verified MetaLeaseSet status to I2CP clients | P0 | Partial | — | Implemented / static |
| PROP-002 | Negotiate NTCP2 padding | P1 | Partial | — | Partially implemented / static |
| PROP-003 | Bound established NTCP2 sessions | P1 | Partial | — | Partially implemented / static |
| PROP-004 | Exclude nearby SSU2 test and relay endpoints | P1 | Partial | — | Partially implemented / static |
| PROP-005 | Adapt SSU2 path MTU | P2 | Partial | — | Partially implemented / static |
| PROP-006 | Separate directional bandwidth and burst budgets | P1 | Partial | — | Partially implemented / static |
| PROP-007 | Enforce diversity across a tunnel path | P1 | Partial | — | Partially implemented / static |
| PROP-008 | Coordinate builds across destinations | P1 | Partial | 006 | Partially implemented / static |
| PROP-009 | Revalidate RouterInfo at selection | P1 | Partial | — | Partially implemented / static |
| PROP-010 | Adapt RouterInfo admission to load | P2 | Different | 009 | Partially implemented / static |
| PROP-011 | Correct stale floodfill information | P2 | Absent | 012 | Partially implemented / static |
| PROP-012 | Offer voluntary automatic floodfill participation | P3 | Partial | — | Partially implemented / static |
| PROP-013 | Make bootstrap reseed asynchronous and cancellable | P1 | Partial | — | Partially implemented / static |
| PROP-014 | Slew the router clock after initial synchronization | P1 | Different | — | Partially implemented / static |
| PROP-101 | Support deferred I2CP delivery | P1 | Partial | — | Partially implemented / static |
| PROP-102 | Multiplex I2CP sessions | P1 | Absent | 101 | Partially implemented / static |
| PROP-103 | Authenticate SAM clients | P1 | Absent | — | Partially implemented / static |
| PROP-104 | Authenticate I2CP clients | P1 | Absent | 103 | Partially implemented / static |
| PROP-105 | Protect SAM and I2CP listeners with TLS | P2 | Absent | 103, 104 | Partially implemented / static |
| PROP-106 | Honor Datagram2 and Datagram3 options | P1 | Different | — | Partially implemented / static |
| PROP-107 | Expose datagram capacity limits | P2 | Different | 106 | Partially implemented / static |
| PROP-108 | Handle Streaming overload with bounded responses | P2 | Partial | — | Partially implemented / static |
| PROP-109 | Import time-based tunnel filters | P1 | Different | — | Partially implemented / static |
| PROP-110 | Verify signed address book updates | P1 | Partial | — | Partially implemented / static |
| PROP-111 | Support multiple destinations per name | P2 | Absent | 110 | Partially implemented / static |
| PROP-113 | Filter IRC client and SOCKS IRC traffic | P2 | Absent | — | Partially implemented / static |
| PROP-114 | Offer a CONNECT-only proxy | P3 | Partial | — | Partially implemented / static |
| PROP-115 | Reuse HTTP connections safely | P3 | Different | — | Partially implemented / static |
| PROP-116 | Support Streamr over I2P | P3 | Absent | — | Partially implemented / static |
| PROP-117 | Pair HTTP server and proxy services | P3 | Partial | — | Partially implemented / static |
| PROP-118 | Retain bounded Streaming close state | P1 | Partial | — | Partially implemented / static |
| PROP-119 | Enforce negotiated Streaming size limits | P2 | Different | — | Partially implemented / static |
| PROP-201 | Announce complete swarms accurately in DHT | P0 | Different | — | Implemented / static |
| PROP-202 | Budget transfers per torrent session | P1 | Partial | — | Partially implemented / static |
| PROP-203 | Coordinate upload slots and reciprocity | P1 | Partial | 202 | Partially implemented / static |
| PROP-204 | Manage redundant endgame requests | P2 | Partial | 202 | Partially implemented / static |
| PROP-205 | Page files and transfers without omissions | P1 | Partial | — | Partially implemented / static |
| PROP-206 | Offer sequential download | P2 | Absent | — | Partially implemented / static |
| PROP-207 | Restore uploaded bytes and activity | P2 | Partial | — | Partially implemented / static |
| PROP-208 | Reduce idle torrent destination resources | P2 | Absent | — | Partially implemented / static |
| PROP-209 | Import metainfo from I2P sites | P2 | Absent | — | Partially implemented / static |
| PROP-210 | Fetch pieces from I2P web seeds | P3 | Absent | 209, 202 | Partially implemented / static |
| PROP-211 | Edit a local rating | P2 | Different | — | Partially implemented / static |
| PROP-212 | Apply actions to search results | P2 | Partial | 205 | Partially implemented / static |
| PROP-213 | Manage shared trackers | P2 | Partial | — | Partially implemented / static |
| PROP-214 | Watch an authorized local import directory | P3 | Partial | — | Partially implemented / static |
| PROP-301 | Propagate signing failures | P0 | Partial | — | Implemented / static |
| PROP-302 | Exchange hybrid transcripts in both directions | P0 | Unverified | — | In progress |
| PROP-303 | Compare extended identity vectors | P1 | Unverified | — | Implemented / static |
| PROP-304 | Explain effective cryptographic capabilities | P2 | Partial | — | Partially implemented / static |
| PROP-401 | Catalog statistics by interval | P1 | Partial | — | Partially implemented / static |
| PROP-402 | Expose bounded I2PControl GetRate | P2 | Absent | 401 | Partially implemented / static |
| PROP-403 | Record operational events | P2 | Partial | — | Partially implemented / static |
| PROP-404 | Report queue health and executor progress | P1 | Partial | — | Partially implemented / static |
| PROP-405 | Validate and persist typed configuration | P1 | Partial | — | Partially implemented / static |
| PROP-406 | Diagnose reachability by address family | P2 | Partial | — | Partially implemented / static |
| PROP-407 | Manage exploratory and client tunnel pools | P2 | Partial | 008, 405 | Partially implemented / static |
| PROP-408 | Page local netDb queries | P2 | Partial | — | Partially implemented / static |
| PROP-409 | Explain peer profile decisions | P2 | Partial | — | Partially implemented / static |
| PROP-410 | Summarize peer concentration | P3 | Absent | — | Partially implemented / static |
| PROP-411 | Manage encrypted destination credentials | P1 | Partial | 504 | Partially implemented / static |
| PROP-412 | Manage router family membership | P3 | Partial | 301, 405 | Partially implemented / static |
| PROP-413 | Inventory local trust anchors | P2 | Partial | — | Partially implemented / static |
| PROP-414 | Import signed reseed bundles from local media | P2 | Partial | 013, 701, 703 | Partially implemented / static |
| PROP-415 | Export filtered bootstrap sets | P3 | Absent | — | Partially implemented / static |
| PROP-416 | Temporarily adjust component log levels | P2 | Partial | — | Partially implemented / static |
| PROP-417 | Maintain logging at the file limit | P2 | Different | — | Partially implemented / static |
| PROP-418 | Guide initial connectivity setup | P2 | Partial | 006, 405, 406 | Partially implemented / static |
| PROP-419 | Customize accessible dashboards | P3 | Partial | — | Partially implemented / static |
| PROP-420 | Search address book entries by source | P2 | Partial | — | Partially implemented / static |
| PROP-421 | Coordinate restart with the supervisor | P2 | Partial | — | Partially implemented / static |
| PROP-501 | Monitor router progress | P1 | Absent | 404 | Partially implemented / static |
| PROP-502 | Respond to memory pressure | P1 | Partial | — | Partially implemented / static |
| PROP-503 | Delegate transport I/O | P1 | Absent | — | Partially implemented / static |
| PROP-504 | Complete delegated core persistence | P1 | Partial | — | Partially implemented / static |
| PROP-505 | Provision torrent storage on OpenBSD | P1 | Different | — | Partially implemented / static |
| PROP-506 | Connect the Windows log worker | P1 | Partial | — | Partially implemented / static |
| PROP-507 | Isolate storage on Windows | P1 | Partial | 504, 506 | Partially implemented / static |
| PROP-508 | Separate Android presentation from the router process | P2 | Absent | — | Partially implemented / static |
| PROP-509 | Delegate purpose-bound signing | P1 | Absent | 301, 504 | Partially implemented / static |
| PROP-510 | Isolate bootstrap bundle verification | P2 | Absent | 013, 701, 703 | Partially implemented / static |
| PROP-601 | Authenticate upstream TLS for server tunnels | P0 | Different | — | Implemented / static |
| PROP-602 | Create and edit persistent services | P1 | Absent | 603 | Partially implemented / static |
| PROP-603 | Reload changed services with recovery | P1 | Partial | — | Partially implemented / static |
| PROP-604 | Retire services without deleting identity | P1 | Absent | 602 | Partially implemented / static |
| PROP-605 | Extend inventory and control across service types | P2 | Partial | — | Partially implemented / static |
| PROP-606 | Group tunnel operations | P2 | Absent | 605 | Partially implemented / static |
| PROP-607 | Accept TLS on client tunnels | P2 | Absent | — | Partially implemented / static |
| PROP-608 | Render QR codes for public addresses | P3 | Absent | — | Partially implemented / static |
| PROP-701 | Bind reseed certificates to subjects and revocation state | P1 | Partial | — | Partially implemented / static |
| PROP-702 | Verify optional ECDSA SU3 signatures | P3 | Absent | 701 | Implemented / static |
| PROP-703 | Require successful SU3 authentication | P0 | Different | — | Implemented / static |

## 2026-11-14 native continuation

Outgoing torrent CANCEL and Fast request-retirement authority are implemented
locally, including exact Reject parsing and atomic selection epochs. This
advances request management but does not complete endgame or establish Java
peer interoperability. Deferred POSIX child ownership and shared SAF transfer
coverage also advance their respective subsystems; the core is still not
fully privilege-separated. See [the current Snark increment](../interoperability/snark-compatibility.md#outgoing-request-cancellation-continuation-2026-11-14).
All new code is Implemented / static; Pending CI compilation / Pending CI tests.

This document records the functional comparison between the official I2P Java
router and openi2pd. It complements [`INTEROPERABILITY.md`](../interoperability/INTEROPERABILITY.md):
that document records wire-level findings and vectors, while this one records
the broader user-visible and administrative feature set.

## I2CP framing-capacity continuation (2026-11-14)

Selective [upstream client-crash review](https://github.com/PurpleI2P/i2pd/commit/de22c17044e0c5072e906133ad75f46633761da4)
found that both local I2CP outbound Data paths omitted existing header and
reserved-prefix bytes from their size guard. A shared checked writer now
uses actual buffer capacity before writing the four-byte length and payload.
The maximum admitted payload is a local framing constraint; the I2CP wire
format, nonce failure status and pinned Java 2.14.0 comparison are unchanged.

Canary-backed boundary and malformed-geometry controls are prepared in the
existing `test-i2cp-blinding-info` target. Implemented / static; Pending CI
compilation / Pending CI tests. This is a safety correction, not evidence
of new protocol parity or a full Java 2.14.1 audit. See the complete
[selective upstream decisions](../upstream-sync.md#openssl-continuation-through-988ef86e-2026-11-14).


## Reference baseline

| Item | Value |
|---|---|
| Repository | <https://github.com/i2p/i2p.i2p> |
| Latest stable verified 2026-11-14 | `i2p-2.14.1`, peeled commit `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`; release published 2026-11-06 |
| Current target tag | `i2p-2.14.1` |
| Target commit (peeled tag) | `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` |
| Tag object | `1e85daffd1d5ab4add91a0fc7af30525dcca2808` |
| Pin verification | External checkout and annotated tag checked against the approved audit. Peer differentials remain pending. |
| Historical audit baseline | `i2p-2.13.0`, commit `9134f808337b401e8e53c73734c81fab04280c9d` |
| Reference use | Read-only external clone. Java compilation is confined to the manual test harness, outside the reference tree. |
| Historical audited C++ tree | `bce8771b` plus the parity increment recorded at that audit |

Older matrices and findings retain their historical Java 2.13.0 evidence.
Read-only 2.14.0 reviews on 2026-10-21 and 2026-10-31 checked the target areas
listed in §18 against pinned source and specifications. Tag existence and
source inspection do not establish feature parity or dynamic interoperability;
unreviewed feature families and all runtime differentials remain tracked under
`NET-026`/`PARITY-008`.

The Java reference is used to understand behavior and specification
compliance, not as an architectural template. No Java code, JVM or Java
runtime dependency is introduced into the daemon, TUI, tools or Android
application.

The newly verified 2.14.1 tag is a separate source reference, not evidence
that the full matrix below has been re-audited or dynamically validated.
Existing reproducible 2.14.0 and 2.13.0 fixtures retain their exact revisions.

## Status vocabulary

| Status | Meaning |
|---|---|
| **Compatible, equivalent** | Wire/behavior evidence is the same by source and specification inspection. |
| **Compatible, implementation different** | Different structure or presentation, same interoperable result. |
| **Partial** | The common path exists; a named sub-case is absent or divergent. |
| **Missing** | The feature has no equivalent in openi2pd. |
| **Implemented, not validated** | Source exists, but no current CI/device/differential run has passed. |
| **Architecturally unnecessary** | Java behavior belongs to its web/JVM application model, not to a native router requirement. |
| **Incompatible with fork goals** | Would require a web admin console, Java runtime, global privilege regression or another excluded design. |

`Implemented, not validated` is not a success claim. All rows in the current
increment remain static until the relevant manual CI workflow and, where
applicable, a device or Java-peer run succeeds.

## 1. Router, identity, transports and netDb

NET-172 remains partial. Buffered NTCP2 frame bodies and native client
tunnel input now use asynchronous reads; NTCP2 bodies share the existing
30-second deadline and tunnels preserve send-buffer backpressure. Empty
streaming sends initiate connection establishment before local data arrives.
These changes are Implemented / static, pending manual CI compilation and
tests. NTCP2 admission, options and establisher socket ownership remain open;
this scheduling change establishes no new Java-peer parity evidence.

| Feature | Java reference | openi2pd implementation | Status | Differences, gaps and interoperability | Files / tests | Priority |
|---|---|---|---|---|---|---|
| Router lifecycle and identity | `router/java/src/net/i2p/router/Router.java`, `RouterContext.java`, `data/RouterIdentity.java` | `daemon/Daemon.*`, `libi2pd/RouterContext.*`, `Identity.*` | Compatible, implementation different | Native lifecycle and lock model; config/state paths intentionally differ. No functional wire divergence found. | Router lifecycle tests; manual daemon tests pending | P0 |
| NTCP2 handshake and data phase | `transport/ntcp2/*`, `NTCP2Payload.java` | `libi2pd/NTCP2.*` | Compatible, implementation different | Replay, SessionConfirmed block ordering, size and termination queueing were aligned in earlier passes. Live PQ/non-PQ handshake still pending. | `test-ntcp2-*`; Java peer test pending | P0 |
| SSU2 handshake, tokens, relay and peer test | `router/java/src/net/i2p/router/transport/udp/*` | `libi2pd/SSU2*.cpp` | Compatible, implementation different | Bounded fragment/receive handling and relay framing exist. OpenBSD live MTU/IPv6 and relay tests remain pending. | SSU2 tests; OpenBSD/peer test pending | P0 |
| SSU2 connection migration | `PeerState2.java` (`MAX_PATH_CHALLENGE_SENDS`, `MAX_PATH_CHALLENGE_TIME`, path state) | `libi2pd/SSU2Session.*` | Implemented, not validated | Added bounded 5/10/20 s retransmission, 30 s deadline, same-family check and old-endpoint retention. A lost challenge no longer terminates the session. | `test-ssu2-preauth`; loss/path test pending | P0 |
| SSU2 flood request flag | `PeerState2.gotRI`, `NTCP2Payload` | `SSU2Session.cpp` RouterInfo handling | Implemented, not validated | A newly accepted/replaced RouterInfo with the request-flood bit is forwarded only by a floodfill and only within the per-key FloodThrottler budget; stale replays are not re-flooded. Amplification and malformed-block tests remain. | SSU2 RouterInfo tests pending | P1 |
| PQ transport variants | `UDPTransport.addSSU2Options`, ML-KEM classes | `PostQuantum.*`, `SSU2*.cpp` | Implemented, not validated | Runtime provider probing now gates publication and key creation instead of a compile-time constant. Cross-provider and Java PQ session vectors are absent. | `test-crypto-x25519-noise-elligator-mlkem-audit`; Java PQ test pending | P0 |
| RouterInfo parsing and validation | `data/router/RouterInfo.java`, `RouterAddress.java`; Java master `ad5c5e91` (post-2.14.1) | `libi2pd/RouterInfo.*`, `NTCP2.cpp`, `SSU2*.cpp`, `Transports.cpp` | Compatible, implementation different | Strict bounded parser with 4 KiB Java ceiling aligned. Dirty worktree keeps bounded ordered address candidates, rejects IPv4-mapped/embedded IPv6 literals, selects by static key/remote host/published/wire order, excludes Yggdrasil SSU2 hosts from transport selection (legacy diagnostic CLI slot retained) and updates caps/introducers across all candidates (`ad5c5e91` disposition; target remains Java 2.14.1). Fuzz/large-RI and live peer fixture execution pending. | `test-routerinfo-java213-parsing`, `test-routerinfo-update-transaction`, `test-ssu2-address-negotiation`, `test-ntcp2-handshake-bounds`; fuzz pending | P0 |
| NetDb store/lookup/floodfill | `networkdb/kademlia/*`, `database/DatabaseStoreMessage.java` | `libi2pd/NetDb.*`, `KadDHT.*` | Partial | Replacement, freshness, DLM/DSRM, clove origin, admission caps and persistence were hardened. Direct-transport garlic lookup is answered while tunnel-delivered lookup is dropped; token-bearing DatabaseStore keeps its token for direct/direct-garlic and is stored without ack for tunnel garlic. Non-floodfills no longer re-flood transport RIs; inbound queues and new-RI maps are capped; cached RouterInfos use durable atomic, filename-bound persistence. Opt-in `floodfillauto` health promotion exists and is distinct from Java's tri-state `router.floodfillParticipant` default. Java go-away RouterInfo, pdrop admission, client-side LeaseSet receipt flags, per-use stale-RI refresh, and full `auto` policy differ; deterministic local caps remain. | `test-tunnel-dsm-policy`; go-away/pdrop/refresh/floodfill-policy vectors pending | P0 |
| Reseeding and SU3 | `util/SU3File.java`, `networkdb/reseed/*` | `Reseed.cpp`, `Config.cpp` | Implemented, not validated | `reseed.verify` now defaults to true; RSA 2048/3072/4096, Ed25519/RedDSA and commit `d3a176029` raw r\|\|s DSA-SHA1 SU3 verification paths exist with fail-closed unsupported handling. Java's trust directory split is aligned statically (`PROP-2054`): signer certificates load from `certificates/reseed`, revocation lists from `certificates/revocations`, and legacy `.crl` files under `certificates/reseed` remain accepted; both directories are compared as complete manifests before publishing. Dirty/native `test-reseed-zip-bounds` and Java `Su3Exchange` cover DSA and existing curves; live signed-bundle/Java cross-vector execution pending. | `test-su3-bounds`, `test-reseed-zip-bounds`, Java `Su3Exchange`; signed-bundle test pending | P0 |
| LeaseSet, LS2, EncryptedLeaseSet, MetaLeaseSet | `core/.../LeaseSet.java`, `LeaseSet2.java` | `libi2pd/LeaseSet.*`, `Blinding.cpp` | Partial | Parsing, expiry, encrypted store key and Meta precedence exist; MetaLeaseSet rejects non-canonical header expiry and revocations (Java would fail the signature), and an older encrypted-LS reply cannot roll back the client cache. Secret-blinded signing/parsing, `i2cp.leaseSetSecret` publication state, AddressBook/SAM/I2CP BlindingInfo sharing and tools `--secret-file` support are implemented statically (`PROP-2004`). Client-side MetaLeaseSet resolution is not a Java 2.14.1 gap: Java client send paths reject MetaLeaseSet with `STATUS_SEND_FAILURE_META_LEASESET` and do not follow Meta entries; native I2CP reports the `MetaLeaseSet` status instead (`I2P-016` dropped). LocalLeaseSet2/LocalEncryptedLeaseSet2 self-verification exists via `SignVerified`; a Java-generated encrypted-LS corpus remains open. | `test-blinding-secret`; LeaseSet tests; Java vector pending | P0 |
| Tunnels and tunnel builds | `router/.../tunnel/*` | `libi2pd/Tunnel*`, `TransitTunnel.*` | Compatible, implementation different | Short/long build and transit paths exist. No live tunnel-build interoperability run has been recorded. | Tunnel tests; live build pending | P1 |
| Garlic and I2NP | `core/.../data/i2np/*`, `router/.../message/*` | `I2NPProtocol.*`, `Garlic.cpp` | Compatible, implementation different | Bounded serialization and NS/NSR validation. Malformed corpus and live Garlic routing remain pending. | `test-protocol-bounds`; fuzz pending | P0 |
| Peer selection and profiles | `peermanager/*`, `Profiling.*` | `libi2pd/Profiling.*`, tunnel pools | Partial | Selection policy differs by design; exact Java profile export/import and peer-ban administration are not user-facing equivalents. | Profile tests; admin tests pending | P2 |

## 2. Cryptography and identities

| Feature | Java reference | openi2pd implementation | Status | Differences, gaps and interoperability | Files / tests | Priority |
|---|---|---|---|---|---|---|
| DSA/ECDSA/EdDSA/RedDSA signatures | `core/.../crypto/SigType.java`, `DSAEngine.java` | `Identity.*`, `Signature.*` | Compatible, implementation different | Types 0–3 and 7/8 have native verifiers/signers. GOST 9/10 is an openi2pd extension not in stable Java. | Signature tests; Java vectors partial | P0 |
| RSA verification, signing and key generation (types 4/5/6) | `SigType.java` 4–6; `DSAEngine`; `KeyGenerator.java`; `RSAConstants.java`; `SigUtil.java`; `RSASigningPrivateCrtKey.java` | `Signature.*`, `Identity.cpp`, `tools/keygen.cpp`, `RouterInfo.cpp` | Implemented, not validated | Modulus widths 256/384/512 with exponent 65537 and private wire layout `n || d` match Java's serialized keys (CRT parameters are in-memory only in Java). Key generation, identity certificate round-trip and signing are implemented statically. Both Java 2.14.1 modes are explicit: SHA*withRSA PKCS#1 v1.5 DigestInfo for byte[] signing and raw NONEwithRSA over a prehashed digest for SU3/hash callers; strict modes reject the other encoding. `IdentityEx`/`PrivateKeys` verification now defaults to Java's DigestInfo mode, and `RawDigest` is passed explicitly for SU3/hash-operand paths (`PROP-2046`); direct `RSAVerifier` construction retains `LegacyAny` only as a compatibility constructor. RouterInfo/LeaseSet still reject RSA identities per Java's DoS policy and LS2 must never advertise RSA. | `test-rsa-identity`, `test-signature-identity-hardening`, `test-routerinfo-rsa-reject`; Java-generated key/signature vector pending | P1 |
| Ed25519ph/type 8 | `SigType.java`, `DSAEngine.altSign` | `Signature.*` | Implemented, not validated | Plain Ed25519 over supplied bytes is used to match Java; a Java-generated type-8 vector is still required. | Existing EdDSA tests | P1 |
| ECIES-X25519-AEAD-Ratchet | `crypto/ecies/*`, `RatchetSKM.java`, `RatchetTagSet.java` | `ECIESX25519AEADRatchetSession.*`, `Garlic.cpp` | Partial | NS/NSR payload pre-validation, replay cache, tag bounds and multi-key LeaseSet selection exist. Secret-blinded I2CP alpha/HostReply derivation is implemented statically. Inbound NEXT_KEY now ratchets only the current tagset with one pending key, a 128 consumed-tag floor, first-tag promotion, 30 s non-extending previous-tagset expiry and weak references (`PROP-2063`), and ACK delivery tokens correlate with I2CP status (`PROP-2034`). NSR retransmission, live hybrid exchange, Java NS/NSR vectors and adaptive timing remain open. | `test-blinding-secret`, `test-eciesx25519-ratchet-session`, `test-ratchet-tag-publication`, `test-i2cp-delivery-status`; Java vectors pending | P0 |
| ML-KEM key handling | proposal 169 / `crypto/mlkem` | `PostQuantum.*`, `Crypto.h` | Implemented, not validated | Runtime provider probe caches support for ML-KEM-512/768/1024 and refuses unsupported key creation. No current CI provider matrix or Java PQ session exists. | ML-KEM audit test; CI provider matrix pending | P0 |
| Elligator and blinding | `Elligator2.java`, `BlindedPublicKey.java` | `Elligator.cpp`, `Blinding.cpp` | Compatible, implementation different | Boundary checks and b33 derivation exist. Case-preserving address handling and secret-blinded b33/alpha derivation (FLAG_SECRET + optional secret, fail-closed without it) were added statically; tools and address-book callers still need secret-aware wiring. | `test-blinding-secret`, Blinding/Elligator tests | P1 |
| Identity/key certificates | `data/Identity.java`, `PrivateKeyFile.java` | `Identity.*`, `Signature.*` | Partial | DSA/ECDSA/Ed25519 and RSA key-certificate layouts are parsed, and RSA key generation, `n || d` private-key validation and identity round-trip are implemented statically. Some legacy certificate combinations remain unsupported. | `test-rsa-identity`, identity tests; malformed corpus pending | P1 |

## 3. Client services and application protocols

| Feature | Java reference | openi2pd implementation | Status | Differences, gaps and interoperability | Files / tests | Priority |
|---|---|---|---|---|---|---|
| I2CP | `core/.../client/I2CP*.java` | `libi2pd_client/I2CP.*` | Partial | Message and LeaseSet flows exist; routing-session cache keys now use the parsed identity hash for every signature type. BlindingInfo consumes the secret separately from the 32-byte auth key, stores records in the shared router registry, HostReply distinguishes missing secret/auth/both, plain hash lookups never auto-blind, and initial non-strict auth allows DestLookup/GetBandwidthLimits (`PROP-2004`, `PROP-2037`, `PROP-2044`). HostLookup now bounds completion by Java's timeout (15 s default; subtract 500 ms above 1.5 s), cancels the timer on completion, distinguishes option lookup failure from plain failure, and suppresses stale completions (`PROP-2052`). Full status table 0..23, `reliability=none` suppression, bounded 256 pending-delivery table, ElGamal/ECIES/ratchet ACK token correlation, local/loopback statuses and single settlement/timeout are implemented statically (`PROP-2034`). Live Java client tests remain open. | `test-blinding-secret`, `test-i2cp-routing-session-key`, `test-i2cp-delivery-status`, lifecycle tests; live I2CP pending | P0 |
| SAM 3.x | `apps/sam/java/src/net/i2p/sam/*` | `libi2pd_client/SAM.*` | Implemented, not validated | Persistent bounded framing, pipelined commands, split SEND payloads, one-word PING/PONG/HELP/QUIT, quoted parameter values, case-insensitive keys and repeated-space command words were added. SAM 3.3 `LISTEN_PROTOCOL` routing, `(type,protocol,port)` duplicate keys and protocol-aware RAW dispatch are implemented statically. | `test-sam-control-framing`, `test-sam-subsessions`, datagram/version tests; live SAM client pending | P1 |
| Streaming | `router/.../client/streaming/*` | `Streaming.*` | Partial | SYN/window/reset and MTU bounds exist. Destination/session access and blacklist lists, router-wide startup blacklist, per-destination `limitAction` (reset/drop/http/http503/bounded custom) and per-port overrides are implemented statically (`PROP-2062`); dirty worktree defaults SYN without MAX_PACKET_SIZE to 1730 MTU and clamps configured message size below 512 up to 512 while refusing >ratchet ceiling. Access/blacklist denials are silent before counters. Live stream and malformed-packet interoperability are pending. | `test-streaming-limitaction`, `test-streaming-*`, `test-ntcp2-handshake-bounds`; live test pending | P1 |
| Datagram1/2/3 | `core/.../client/Datagram*.java` | `Datagram.*`, `util.*` | Partial | Repliable/raw, ports, auth and zero-length options are implemented. Dirty worktree adds Java UTF-16 `String.compareTo` option ordering for parse/serialize, strict complete/ordered/duplicate-free/empty-key option rejection, Datagram1 nonempty-options refusal and null options for zero-length blocks. Datagram2 offline-signature Java vectors and per-session version selection remain. | `test-datagram-options`, `test-datagram-dispatch`, `test-datagram-version-dispatch`; Java vector pending | P1 |
| Client and server tunnels | `apps/i2ptunnel/java/src/net/i2p/i2ptunnel/*` | `libi2pd_client/ClientContext.*`, `I2PTunnel.*`, `I2PTunnelHTTP.h` | Partial | Native client/server tunnel configuration exists; managed profiles and typed TUI/Android editing cover a bounded subset of Java's editor. Server-tunnel parsing aligns Java's boolean `rejectUserAgents` plus `userAgentRejectList` (legacy native list value accepted), disabled-by-default POST throttling with defaults 300 s window/1200 s peer hold/600 s total hold (`PROP-2049`), and `I2PHTTPServerSession` keep-alive/pipelined second-request policy with strict framing, bounded pipeline/request caps and phase timeouts (`PROP-2061`). Persistent streaming acceptors now use ownership tokens and owner-scoped admission/HTTP/rejection policy, so stopping a displaced tunnel cannot disable a successor; SAM forwards use the same exact-token revocation (`CONC-031`, `PARITY-DEC26-15`). Java type aliases are accepted; Java `i2ptunnel.config` import/export, `delayOpen`, DCC and full managed-profile option coverage remain open. Prepared `tests/interop/I2PTunnelExchange.java`/`tunnel-proxy-exchange.sh` exercise bidirectional Java/native HTTP/TCP through HTTP proxy, SOCKS and client tunnels, with negative loopback/clearnet controls; not executed. | `test-i2ptunnel-targets`, `test-i2ptunnel-http`, `test-i2ptunnel-server-http`, `test-i2ptunnel-stop`; live Java matrix pending | P1 |
| HTTP proxy | `apps/i2ptunnel/java/src/net/i2p/i2ptunnel/HTTPProxy.java` | `libi2pd_client/HTTPProxy.*`, `I2PTunnelHTTP.h` | Compatible, implementation different | Native proxy; header lifetime/compaction and Basic/Digest hardening retained. Explicit tunnel sections use `ProxyAuthScope::Section` and do not inherit global `httpproxy.auth.*`/`http.auth`; global and paired `httpbidirserver` proxies keep global behavior (`PARITY-DEC26-16`). Java alias `httpclient` maps to `httpproxy`. Dirty worktree adds fixed non-mutating local `proxy.i2p` `/`, `/add`, `/b32` replies before lookup, b32 502/504/400 status mapping, single-label clearnet refusal before resolver, 503 no-outproxy status, I2P public-suffix supercookie `Set-Cookie` stripping and outproxy credential cleansing (SEC-4508/REG-0499). State-changing `/add`/`/b32`/theme pages and per-tunnel Java auth-hash/outproxy compatibility remain open. Prepared Java/native HTTP proxy matrix is not executed. | `test-http-proxy-limits`, `test-i2ptunnel-http`, `test-proxy-auth`, `test-http-url`; live proxy pending | P2 |
| SOCKS proxy | `apps/i2ptunnel/java/src/net/i2p/i2ptunnel/SOCKS*.java` | `libi2pd_client/SOCKS.*` | Compatible, implementation different | Native SOCKS4/4a/5 CONNECT/UDP/RESOLVE/auth retained; explicit sections no longer inherit global auth; bounded canonical Java `ipmapping.<ip>=<domain>` mappings (no DNS) apply before classification; Java aliases `sockstunnel`/`socksirctunnel` accepted; upstream-success reply and coalesced payload use deadline-bounded async writes and safe `SocketsPipe` handoff (`PARITY-DEC26-16`). Per-port outproxies/credentials, Java per-user hash auth and live differential tests remain open. Prepared Java/native SOCKS matrix is not executed. | `test-socks-resolve`, `test-socks-address`, `test-proxy-auth`; live tests pending | P2 |
| Address book, .i2p and b32/b33 | `apps/addressbook/java/src/net/i2p/addressbook/*`; [Proposal 112](https://i2p.net/en/proposals/112-addressbook-subscription-feed-commands/) | `libi2pd_client/AddressBook.*` | Partial | Native TUI and Android support bounded entry and subscription-source administration. Signed Proposal 112 parsing/verification (`sig`/`oldsig`, date/expiry and action transitions) and an explicit local review queue are implemented statically; dirty worktree verifies ordinary property-bearing entries (including date/expires metadata) over Java UTF-16 `String.compareTo` order with Java Blockfile per-key/per-value bounds plus native 8 KiB whole-line bound, keeps verified properties passive/model-only and persists them in bounded `#prop` comment rows with load pruning and no-index pruning (STORE-4502/REG-0496). Subscription comment parsing strips full-line `;` and `#` from any point on a line (`PROP-2051`); HTTPS subscription fetching verifies TLS 1.2+ with system trust plus optional bounded `certificates/ssl` anchors, SNI/hostname checks, at most five I2P-only redirects without downgrade and original-identity metadata (`PROP-2040`), with no CRL processing; Java 2.14.1 itself does not perform verified `.i2p` HTTPS. Preserve origin/tombstone checks and review authority; dynamic signed-feed vectors remain pending. | `test-addressbook-actions`, `test-addressbook-persistence`, `test-addressbook-case`, `test-addressbook-subscription-tls`, `test-addressbook-subscription-redirects`; signed Proposal 112 corpus pending | P0 |
| Naming and destination lookup | `client/NamingService.java`, `LookupDestJob.java` | `AddressBook.*`, `Destination.*` | Partial | Local and remote lookup paths exist; secret-blinded key parsing/derivation, AddressBook/SAM/I2CP BlindingInfo wiring and HostReply secret/auth result separation exist; HostLookup request timeout is implemented statically (`PROP-2052`), while live Java client tests remain pending. | `test-blinding-secret`; AddressBook/Destination tests | P1 |
| I2PControl and local APIs | `apps/i2pcontrol/java/net/i2p/i2pcontrol/*` | `daemon/I2PControl*`, TUI IPC | Partial | Native JSON-RPC/control compatibility is retained, but not every Java console action has a TUI/Android equivalent. `knownpeers` now excludes the local router and `i2p.router.net.status[.v6]` translates native states to Java's `NETWORK_STATUS` ordinals (`PROP-2050`). Password changes persist a native openi2pd-i2pcontrol-v1 PBKDF2-HMAC-SHA256 artifact with legacy migration, token invalidation, `SettingsSaved` and fail-closed ambiguous-write locking (`PROP-2018`); it is not byte-compatible with Java bcrypt. Commit `6de706c2a` plus dirty test fix adds provisioned TLS leaf policy (never replace/validate both/create-only when both absent in direct storage/delegated read-only/OpenBSD unveil read) (SEC-4503/REG-0491), and dirty JSON-RPC adds Host DNS-rebinding guard, scalar IDs/params/null parsing, required parameter and password-before-API order, `Token` handling, `API:1` envelopes and conflicting operand rejection (IPC-4505/REG-0502). Generic config writes are deliberately excluded. | `test-i2pcontrol-json`, `test-i2pcontrol-parity`, `test-i2pcontrol-credential`, `test-i2pcontrol-socket`, `control-security-static`; parity matrix below | P2 |

## 4. I2PSnark and BitTorrent

| Feature | Java reference | openi2pd implementation | Status | Differences, gaps and interoperability | Files / tests | Priority |
|---|---|---|---|---|---|---|
| Metainfo, magnets and creation | `apps/i2psnark/.../Torrent.java`, `CreateTorrent.java` | `TorrentsCreator.*`, `Torrents.*` | Implemented, not validated | Bounded v1 creation, piece hashing, tiers, privacy, cancellation/progress and magnet parsing exist. Minimal public magnets include optional `dn` and `&xl=<total>` (Android share validates exactly that shape and does not duplicate `xl`; `PROP-2056`). Pure v2 is unsupported; hybrid validation is not claimed. Android private-root creation sends `TORRENT-CREATE-V1` with auto/piece size, public/private, tracker tiers/catalog and exposes a distinct `TORRENT-CREATE-CANCEL` action plus bounded creation progress (`PROP-2060`). | Creator/magnet tests; Android `TorrentControlTest`; Java torrent exchange and Android device run pending | P0 |
| Metainfo rewrite and editing | `I2PSnarkServlet.displayTorrentEdit/saveTorrentEdit`, `MetaInfo.java` | `Torrents.*`, `TorrentsTunnel.*`, TUI/Android | Implemented, not validated | Comment, created-by, creation date, url-list, encoding and unknown top-level keys survive tracker/metadata rewrites; comment and created-by are editable on a paused torrent through bounded TUI IPC and Android. Over-bound extras fail the rewrite instead of truncating. | `test-torrents-engine-interop`, TUI/Android command tests; CI pending | P1 |
| Piece storage, .part and resume | `Piece`, `Storage`, `Snark` resume handling | `Torrents.*`, `TorrentPayloadStorage.*` | Implemented, not validated | Resume/final-name data is now re-hashed before availability; pending writes are withheld; failures invalidate the piece. Real restart/crash and SAF provider tests remain. | `test-torrents-verify-parity`, storage lifecycle pending | P0 |
| Trackers, tiers and private swarms | `Snark` tracker classes, BEP 3/12 | `TorrentsTunnel.*`, `Torrents.*` | Implemented, not validated | Both compact and list-of-dicts peer responses, per-entry rejection, peer caps, min-interval/tracker-id and percent-encoded peer id are implemented. Private torrents announce only the primary `announce` URL and ignore `announce-list`; announce parameters append to a pre-existing query string; initial discovery sends `event=started`; HTTP connections default to port 80 and include an explicit URL port in `Host` without rewriting stored URLs; UDP dispatch failure returns false and records the failure ladder (`PROP-2056`, `PROP-2057`). HTTP tracker phases use 45 s connect/60 s body-inactivity (5 s fast stopped connect), and BEP 15 uses 15->120 s retransmission with 60/45/5 s budgets, max 3 resends and stable transaction payload/ID (`PROP-2058`). Tracker edits preserve top-level metainfo such as comment, created-by, creation date and url-list. BEP 12 failover/tier shuffling and live Java tracker tests remain open. | `test-torrents-verify-parity`, `test-torrents-tracker-dispatch`, `test-torrents-admission`; live tracker pending | P0 |
| DHT and PEX | `apps/i2psnark/.../DHT*`, `PeerCoordinator` | `TorrentsDHT.*`, `Torrents.*` | Partial | DHT KRPC/token/bounds and 32-byte PEX exist; PEX now sends inbound/outbound with bounded tracking. Legacy BEP 5 PORT message type 9 accepts only a two-byte port in 1..65534 on an established authenticated non-private peer with DHT support and shares the DHT hint throttle (`PROP-2057`). Incoming BEP 10 `metadata_size` outside the Java peer ceiling clears remote size; the BEP 9 peer metadata ceiling is the Java 1,638,400 bytes while local metainfo parse/import/creation/persistence remain capped at 8 MiB (`PROP-2059`). The own-bucket rendezvous path reuses local peers and publishes our destination with seed/private/cap guards. DHT source authenticity and live Java trackerless exchange remain open. | DHT/PEX tests; live test pending | P0 |
| Peer connection limits | Java connection-manager/peer limits | `Torrents.*`, `TorrentsTunnel.*` | Implemented, not validated | Per-torrent/global peer and dial caps, bounded accepts and idle rotation were added. Peer inactivity follows Java: 240 s only for an unwanted remote seed, 480 s otherwise, using both send and receive activity with strict expiry (`PROP-2057`). No live exhaustion test exists. | `test-torrents-verify-parity`, `test-torrents-scheduler`; stress test pending | P1 |
| Comments, ratings and metadata | `apps/i2psnark/.../Comments*`, `ut_comment` | `TorrentsComments.*` | Implemented, not validated | Opt-in negotiated exchange; empty bencode strings and private suppression retained. Java peer exchange and consent tests remain. | Comment codec tests; Java peer pending | P2 |
| Native TUI/Android control | Java web UI (functional equivalent only) | `TuiProtocol`, `tui/*`, Android torrent fragment | Partial | Native typed control includes force recheck, metainfo comment/created-by editing, selected-file verification/promotion and Android remove-with-data, with commands retained on the torrent service thread. Durable queue recovery, uploader-slot/bandwidth controls and crash recovery remain incomplete. | TUI/IPC/Android tests; device test pending | P0 |

## 5. Administration, TUI and Android

Java console behavior is separated from its JSP/HTML/JavaScript presentation. The
replacement is native terminal and Android UI over bounded local IPC/JNI.

| Operation | Java reference | openi2pd surface | Status | Notes / gaps | Priority |
|---|---|---|---|---|---|
| Router status and diagnostics | `apps/routerconsole/.../RouterConsoleRunner`, status pages | TUI Status/Connections; Android Dashboard/Network/Statistics | Compatible, implementation different | Read-only snapshots are bounded. Advanced Java graph/profile pages are summarized rather than copied. | P1 |
| Logs | `apps/routerconsole/.../LogsHelper`, log pages | TUI Logs; Android Logs/settings | Compatible, implementation different | Native log queue and levels. Android validates the closed set and applies the saved level to the running logger on the service worker; TUI has ADMIN LOGLEVEL. | P1 |
| Transit toggle, bandwidth, share | `RouterConsoleRunner`, `configui` | TUI ADMIN TRANSIT/BANDWIDTH/SHARE; Android Runtime admin | Implemented, not validated | Both surfaces send closed typed operations through the daemon queue; Android uses the service worker and dedicated JNI calls. These operations change live state and do not write preferences/configuration. Dynamic Android and daemon checks pending (`PARITY-022`). | P1 |
| Reseed | Java console reseed action and reseed status | TUI ADMIN RESEED; Android Reseed NetDb action | Implemented, not validated | Single-flight NetDb reseed; no URL/path input. Android calls the service worker and shows a bounded result. Signed bundle/device test pending. | P0 |
| Tunnel reload | `I2PTunnel` config reload | TUI ADMIN RELOAD TUNNELS; Android Reload tunnels | Implemented, not validated | Reuses `ClientContext::ReloadConfig`; no arbitrary file path. | P1 |
| Shutdown/graceful drain | Java console shutdown | TUI ADMIN SHUTDOWN GRACEFUL/IMMEDIATE/CANCEL | Implemented, not validated | Typed modes only; immediate shutdown requires typed confirmation. Signal/IPC paths remain daemon-owned. | P0 |
| Router-wide configuration | Java config UI | TUI read-only snapshot; settings files/Android preferences | Compatible, implementation different | There is deliberately no generic TUI config writer. Android validates and persists a closed set. | P1 |
| Client/server tunnel editing | Java I2PTunnel web editor | TUI Destinations/reload; Android Tunnels | Partial | Existing configuration can be reloaded and bounded managed profiles (v1-v4) are created/edited/retired through typed TUI/Android operations; external INI sections remain read-only and UDP/torrents profile types plus advanced Java options are not yet editable. No web editor is introduced. | P1 |
| Address book editing | Java addressbook UI | TUI Destinations; Android Address book screen | Implemented, not validated | List/add/replace/remove, deleted-host block/unblock and subscription source list/add/remove use bounded local TUI IPC or typed app-internal JNI methods, full base64 identities only, and do not delete key material. Automatic merges never re-point a known name (Java `Daemon.java` precedence). | P1 |
| Peer/netDb browsing and bans | Java netDb/peers pages, `ConfigPeerHandler` | TUI NetDb (`b`/`u`), Android Runtime admin, `BLOCKLIST` | Implemented, not validated | Bounded read-only views plus startup operator blocklist counters and an in-memory runtime router ban set (1024 entries, cleared on restart, enforced through `IsRouterBanned`). TUI and Android expose typed ban/unban actions; the detailed blocklist view and per-router profile diagnostics remain narrower. | P2 |
| Client services | Java I2PTunnel/proxy/SAM status pages | TUI Services (`v`); Android Runtime admin | Compatible, implementation different | Bounded inventory of TCP/UDP client and server tunnels, HTTP/SOCKS proxies and SAM/BOB/I2CP servers; public b32 destinations only, no keys or paths. Typed start/stop/batch, managed-profile create/edit/retire, TLS/agent/gzip and reload preview/apply are implemented statically; restart-per-service, UDP/torrent managed profiles and external INI editing remain absent. | P2 |
| I2PSnark operations | Java Snark UI | TUI Torrents + Android native panel | Partial | Pause/start/recheck/priorities/comments/tracker operations; force recheck requires a paused torrent and hashes all pieces. Selected-file completion drives local Seeding status and per-file `.part` promotion, while tracker `left`/`event=completed` are whole-torrent (Java `TrackerClient`); mixed final/`.part` restarts verify only fully backed pieces and resume bitfields require exact padding. Private swarms are labeled and use a fixed primary tracker. Metainfo editing, Android remove-with-data, durable unresolved magnets and bounded eight-uploader rotation exist. Advanced ranking and global/per-torrent/per-peer bandwidth queues remain pending; source presence is not live Java parity. | P0 |
| Themes/accessibility | Java web themes | TUI themes; Android Material 3 light/dark | Compatible, implementation different | Native focus, screen-reader labels and responsive layouts exist; device validation pending. | P2 |
| Web console, JSP, HTML, CSS, JS | Java router console | None | Incompatible with fork goals | Intentionally removed. No administrative web technology is reintroduced. | — |

## 6. Security, privilege separation and resource limits

| Requirement | Java reference | openi2pd implementation | Status | Differences, gaps and risks | Files / tests | Priority |
|---|---|---|---|---|---|---|
| Log worker isolation | Java logging model | `privsep/LogWorker.*`, supervisor | Implemented, not validated | Opt-in separate process/supervisor. Queue quota and live failure tests remain. | Privsep tests; CI pending | P1 |
| Torrent storage worker | Java local filesystem | `privsep/StorageWorker.*`, `TorrentStorageWorker.*` | Implemented, not validated | Opt-in isolated payload/metadata operations, bounded IPC, no parent-IO fallback. Windows backend and provider death tests remain. | Storage-worker tests; CI/device pending | P0 |
| Router fixed-file persistence | Java persistence | `privsep/RouterStorage.*`, `privsep/Protocol.h`, `PersistentStorage.*`, `RouterContext.*` | Implemented, not validated | Four fixed router files delegated for writes and, over IPC protocol v7 message types 46/47, fixed-file reads (ids 1..4, 32 KiB cap, generation echo, Ok/Missing/Rejected, scrub on failure/absence); configured delegated storage or signer without an installed reader fails closed, and the signer requires delegated router storage on Linux foreground runs while failed workers are bounded-stopped and disowned (`PROP-2064`). netDb/config/profile/client authorities remain in the network-capable parent. | Router-storage, privsep-protocol, routercontext tests; CI pending | P0 |
| Network/router/verifier processes | Java separate processes/threads | Not implemented | Missing | The daemon still combines network, long-term keys and most persistence. Do not claim global privilege separation. | Architecture work; negative capability tests pending | P0 |
| pledge/unveil | Java sandbox is JVM-specific | OpenBSD daemon/privsep code | Partial | OpenBSD startup/worker policies exist; router-storage post-pledge spawn path must be revalidated. | OpenBSD CI; policy tests pending | P0 |
| Untrusted-input bounds | Java parsers | All native parsers | Partial | Fixed buffers, caps and fuzz targets exist. Sanitizer/fuzz execution has not run for this tree. | Fuzz/sanitizer CI pending | P0 |
| Anonymity restrictions | Java router policy | Router/tunnel/DHT code | Compatible, implementation different | No web console, no cleartext torrent path and no external proxy fallback introduced. Live anonymity testing is inherently limited. | Security review; live test pending | P0 |
| Android process/SAF boundary | Java Android app | Binder/AIDL broker, JNI | Partial | Separate broker and scoped grants exist; device death/revocation and network separation remain unvalidated. | Instrumentation/device CI pending | P0 |

## 7. What the current increment changed

Implemented by static analysis in this increment; pending CI compilation and
pending CI tests:

- SSU2 migration retransmission/deadline and old-address retention.
- Runtime ML-KEM provider probing and fail-closed key creation.
- Reseed verification enabled by default, RSA/Ed25519 SU3 verification and
  RSA identity verification.
- SAM persistent bounded framing, pipelined commands, one-word control grammar
  and case-insensitive option keys.
- I2CP routing-session keys based on the parsed identity hash.
- Address-book case folding with preserved b33 labels.
- Torrent resume/final-name re-verification, tracker parsing/limits, private
  swarm announce selection, PEX, per-torrent peer IDs and connection caps.
- A typed daemon-owned TUI admin queue for reseed, shutdown, reload, bandwidth,
  share, transit and log level.
- Android Reseed NetDb and runtime log-level apply, using a confirmed menu
  action, the service worker, a closed native set and no main-thread JNI.
- Deleted-host tombstones with bounded wildcard matching, atomic persistence,
  TUI `ADDRESS-BLOCK`/`ADDRESS-UNBLOCK` and Android block/unblock dialogs.
- I2PSnark metainfo preservation and comment/created-by editing through the
  paused-torrent control path, plus Android remove-with-data.

No compiler, CTest, sanitizer, fuzzer, Java peer, service manager, Android
device, OpenBSD, Windows or live-network run has validated these changes.

## 8. Remaining implementation order

1. Validate Android address-book/subscription, tunnel and runtime-admin flows,
   including the newly added live transit/bandwidth/share JNI path, with
   manual Gradle/JNI/Lint/device CI.
2. Close controlled interoperability gaps: Java PQ/non-PQ handshakes, signed
   SU3 bundle, RSA key vector, SAM `LISTEN_PROTOCOL` differential, I2CP
   secret-blinded lookup and Datagram2 offline vector.
3. Validate durable magnet recovery and eight-uploader rotation; complete
   bandwidth scheduling, Windows storage and worker recovery. Metainfo edit
   and Android remove-with-data are in the current static increment.
4. Move network/router/verifier responsibilities out of the network-capable
   parent before making any global privilege-separation claim.
5. Add dynamic TUI/admin, Android device, OpenBSD/LibreSSL, Windows and
   sanitizer/fuzz evidence through manual GitHub Actions.

## 9. Non-goals

- Reimplementing JSP/HTML/CSS/JavaScript router-console presentation.
- Embedding a JVM, Java runtime, browser engine or Node process.
- Copying Java internal threading, class structure or accidental bugs.
- Weakening signature, AEAD, path, grant or untrusted-input validation to make a
  test pass.
- Claiming protocol or feature equivalence from source inspection alone.

## 10. Scoped 2.14.0 audit backlog (2026-10-21)

These candidates were identified by read-only comparison with the pinned Java
tree. They are appropriate native work, but none is implemented by the current
increment; they remain `PARITY-014` in `TODO.md`.

| Area | Candidate | Current status | Priority |
|---|---|---|---|
| Router/netDb | Per-requester DatabaseLookup and per-key flood throttles, direct exploratory/ANY rejection from floodfills, bounded stale-RouterInfo refresh | Partially implemented / static: the floodfill 14 / non-floodfill 3 budget, non-floodfill EXPL+ANY drop, transport-RI flood admission and 54/75-minute freshness predicates are implemented; per-use expiry on selection, probabilistic store admission, non-floodfill local lookup/go-away RI, LeaseSet receipt flags, bounded cache maintenance and startup load caps remain | P1 |
| Router/reseed | Proposal 147 `?netid=` on SU3 URLs and multi-source/minimum-RouterInfo acceptance | Implemented / static for `netid` plus the two-server/100-RI threshold; no dynamic validation | P2 |
| Router/security | Read-only startup IP/CIDR and router-hash blocklist with bounded parser and existing transport/netDb enforcement points | Implemented / static: `blocklist.txt` parser, atomic snapshot, transactional admin reload, SSU2/NTCP2 admission, netDb store/selection and `IsRouterBanned`; bounded in-memory runtime bans; offline regional table; hostnames skipped; no live GeoIP/country feed | P1 |
| Client tunnels | Server-tunnel `filterDefinition` parser, thresholds, file lists, recorders and reset rejection | Implemented / static in §17 (parser/evaluator, admission predicate, drop/reset) | P1 |
| Streaming | Concurrent active-stream cap, minute/hour/day and total incoming limits, destination-hash counting after signature validation, `limitAction` drop/reset/HTTP/custom | Implemented / static: active New/Open streams share the Java cap across inbound/outbound (closing/closed release); per-peer and total windows; Java 429 Denied with reason Retry-After, bounded custom response, DROP_OVER_LIMIT and port 443 reset; `http503` remains an explicit local extension. Per-destination/session `i2cp.enableAccessList`/`i2cp.enableBlackList`/`i2cp.accessList`, `i2p.streaming.limitAction` and immutable startup `i2p.streaming.blacklist` are implemented statically (`PROP-2062`); access/blacklist denials are silent before counters with per-port overrides. Pending CI compilation/tests | P1 |
| SAM | `LISTEN_PROTOCOL`, protocol+port RAW/DATAGRAM receiver dispatch, per-subsession datagram version, duplicate rejection and receiver reset on `SESSION REMOVE` | Implemented / static: protocol-aware RAW dispatch, `(STYLE,protocol,port)` duplicate keying and reset; the per-subsession datagram version and the 2.14.0 per-style listen protocol are corrected in §16, and the Java differential remains pending | P1 |
| Proxies | Local HTTP 407 Basic/Digest and SOCKS5 username/password authentication with constant-time checks and no credential forwarding | Implemented / static for Basic, RFC 7616 MD5/SHA-256 Digest and SOCKS5 RFC 1929; live differential pending | P1 |
| Administration | Read-only peer profile diagnostics and client/server tunnel inventory; per-tunnel runtime start/stop; Android live router controls | Partial: subscription-source editing, router ban/unban, per-tunnel start/stop and live Android transit/bandwidth/share controls are implemented statically; profile diagnostics remain narrower | P2 |
| I2PSnark | Selected-file promotion, uploader-slot allocation and per-session/per-torrent bandwidth limits | Partial: selection/promotion, tracker `left`/`completed`, announce scheduling, bounded eight-slot rotation, session budgets and outgoing CANCEL are implemented statically; layered bandwidth and Java differential remain | P0/P1 |

The Java console's JSP/HTML/JavaScript, console authentication, plugins,
update downloads, generic configuration writer, keyring/family certificate
editing and restart actions remain non-goals or service-manager concerns as
recorded in §9 and §5.

## 11. User-services continuation (2026-10-21, static)

| Area | Candidate | Current status | Tracking |
|---|---|---|---|
| HTTP proxy | Case-insensitive `.i2p`/`.i2p.alt` routing, `.i2p.alt` lookup alias, loopback/private clearnet outproxy refusal | Implemented / static | `HTTP-101`, `AB-101` |
| SOCKS | IP-literal ATYP conversion, case/underflow-safe I2P suffix, port-0/private target rules | Implemented / static | `SOCKS-101` |
| SOCKS UDP ASSOCIATE | Per-datagram RFC 1928 headers, I2P-only destination filtering, bounded reply mapping, bind-hint handling and stop cleanup | Implemented / static; pending CI | `SOCKS-101` |
| Streamr | Initial subscribe request plus five 2 s retries and 10 s cadence, with 60 s expiry and unsubscribe on stop | Implemented / static; pending CI | `PROP-116` |
| Address book | subscription 5 MiB/entry caps, `www.` fallback, tombstone enforcement on lookup/jump insert | Implemented / static | `AB-102..AB-105` |
| Reseed | TLS chain/hostname verification, 8 MiB SU3 / 1 MiB entry / 400-entry bounds, network bundle freshness | Implemented / static | `RS-102..RS-106` |
| Client/server tunnels | Reload applies changed section policy, server TLS verification, inventory/start-stop, HTTP response parser limits | Missing / Partial | `PARITY-014/015` |
| Administration | Read-only client/SOCKS tunnel inventory, per-tunnel start/stop, Android tunnel/address replace UI | Missing / Partial | `PARITY-014/015` |

These changes do not add a browser/web console. HTTP/SOCKS outproxy traffic,
I2P-only resolution and reseed transport authentication remain the privacy
boundaries; no service silently falls back to clearnet for a name classified as
I2P. All rows remain pending manual CI compilation/tests; no live proxy,
reseed, Android or Java peer evidence exists.

## 12. Full-equivalence program (2026-10-25)

For that historical 2026-10-25 planning baseline the goal was functional
equivalence with the then-pinned Java 2.14.0 target (the current approved
target is 2.14.1), not class/threading identity and not a claim based on
source inspection. Each
workstream is implemented only from the referenced Java source, keeps the
native architecture and wire compatibility, and lands with prepared native
tests. Dynamic equivalence requires the manual differential harness and is
never inferred from this document.

Reference root: `i2p/i2p.i2p` tag `i2p-2.14.0`, commit
`3c98503c5f14efe7bdd783528ba7f621f12d8081`. Local Java trees are never
vendored or executed by agents.

| Order | Workstream | Java reference | Native surface | Acceptance evidence |
|---|---|---|---|---|
| 1 | Streaming admission: per-peer/total minute/hour/day counters and `limitAction` reset/drop/HTTP/custom | `apps/streaming/java/.../impl/ConnThrottler.java`, `ConnectionManager.java`, `ConnectionOptions.java` | `libi2pd/Streaming.*`, `Destination.*`, `ClientContext.cpp` | Implemented / static: counters, shared active-stream cap, Java 429/custom/503 replies, DROP_OVER_LIMIT and port 443 reset. Prepared tests; rejection packet bytes are unit-checked but the live Java/native differential remains pending |
| 2 | SAM 3.3 `LISTEN_PROTOCOL`, protocol/port RAW/DATAGRAM dispatch, per-subsession datagram version, duplicate rejection, receiver reset on `SESSION REMOVE` | `apps/sam/java/src/net/i2p/sam/*` | `libi2pd_client/SAM.*`, `libi2pd/Datagram.*` | Protocol-aware RAW/DATAGRAM dispatch, per-style 17/19/20 keying and per-send datagram framing implemented statically with `test-sam-subsessions`/`test-datagram-version-dispatch` (§16); Java differential run pending |
| 3 | Local proxy authentication: HTTP 407 Basic/Digest, SOCKS5 username/password, constant-time comparison, no credential forwarding | `apps/i2ptunnel/java/src/net/i2p/i2ptunnel/I2PTunnelHTTPClient*.java`, SOCKS sources | `libi2pd_client/HTTPProxy.*`, `SOCKS.*` | Basic/Digest and SOCKS5 parsers, constant-time checks, fail-closed config and no-header-forward tests implemented statically (`test-proxy-auth`, `test-http-proxy-limits`); live Java differential run pending |
| 4 | Server-tunnel `filterDefinition`: files, explicit rules, thresholds, recorders, reset action | `apps/i2ptunnel/java/src/net/i2p/i2ptunnel/access/*` | `libi2pd_client/ClientContext.*`, `I2PTunnel.*` | Parser/file fixtures, reset/accept vectors, Java tunnel differential run |
| 5 | Operator IP/CIDR and router-hash blocklist with bounded parsing and transport/netDb enforcement | `router/java/.../Router.java`, `Banlist.java`, `NetworkDatabaseFacade.java` | `libi2pd/Config.*`, `Transports.*`, `NetDb.*` | Parser bounds, enforcement-point tests, no reload race; live Java differential run |
| 6 | NetDb per-requester/per-key admission and bounded stale-RouterInfo refresh | `router/java/.../networkdb/*` | `libi2pd/NetDb.*` | Throttle/refresh vectors; floodfill differential run |
| 7 | Per-tunnel inventory/start-stop and Android live controls | `apps/routerconsole/java/...`, `apps/i2ptunnel/java/...` | TUI IPC, `daemon/TuiServer*`, Android JNI/UI | Protocol round-trips, start/stop lifecycle tests, device run |
| 8 | I2PSnark durable magnet queue, uploader slots and bandwidth scheduling | `apps/i2psnark/java/src/org/klomp/snark/*` | `libi2pd_client/Torrents*`, storage worker, TUI/Android | Selected-file verification/promotion is implemented statically; remaining acceptance needs restart/recovery, queue/priority/bandwidth vectors and Java Snark differential runs |
| 9 | Network/router/verifier process separation and remaining persistence authority | JVM-specific; I2P Java is the behavioural reference only | `privsep/**`, `daemon/**` | Negative-capability tests, crash/restart, Linux/OpenBSD/Windows runtime evidence |

Cross-cutting rules:

- A workstream is not "done" with a partial wire action. The Streaming
  counters and `limitAction` response shapes are implemented statically but
  remain pending manual CI and Java differential evidence; SAM is not
  complete without receiver reset on `SESSION REMOVE`.
- Every workstream adds its native regression before manual CI dispatch; a
  differential harness result is recorded in `PROGRESS.md` with the CI run ID.
- No equivalence claim is made for a workstream until its manual Java/native
  differential run passes. Source comparison is evidence for implementation,
  not for equivalence.
- The PARITY-014 backlog and TEST-024 static-audit residuals remain the
  tracking entry points.

## 13. 2.14.0 administration, router and client-service audit (2026-10-25, static)

Four read-only audits compared the native tree with the pinned Java 2.14.0
sources (raw files only; nothing vendored or executed). The findings below are
implementation evidence, not dynamic equivalence. Every row remains
`Pending CI compilation` and `Pending CI tests`.

| Area | Candidate | Java reference | Native status after this increment | Tracking |
|---|---|---|---|---|
| Router/security | Startup operator blocklist (IPv4 address/range/CIDR, IPv6 literal with `;`, base64 router hash), bounded parser, immutable snapshot, transport/netDb enforcement | `Blocklist.java`; `Router.java` startup order | Implemented / static | `PARITY-016` |
| Router/security | In-memory runtime router ban (until restart) consulted by `IsRouterBanned` | `Banlist.java` soft/forever classes | Implemented / static (subset: permanent bans only) | `PARITY-016` |
| Router/netDb | Floodfill 14 vs non-floodfill 3 lookup budget; drop ANY and EXPL on a non-floodfill before charging the throttle | `LookupThrottler.java`; `FloodfillDatabaseLookupMessageHandler.java` | Implemented / static | `PARITY-016` |
| Router/netDb | Go-away RouterInfo on store ack / lookup replies, probabilistic store admission (`LIMIT_ROUTERS`/pdrop), per-use stale-RouterInfo refresh, `router.floodfillParticipant` alias | `HandleFloodfillDatabaseStoreMessageJob`, `KademliaNetworkDatabaseFacade` | Partial: deterministic caps and the 54/75-minute predicates are implemented; pdrop, go-away and per-use expiry remain | `PARITY-020`/`DB-127`/`NET-176` |
| Client services | Server-tunnel `filterDefinition` access semantics (thresholds, explicit/file elements, recorders, reset/drop) and the pre-accept reject seam shared with Streaming `limitAction` | `access/*`, `ConnectionManager.java` | Implemented / static in §17 and the December 24 continuation (parser/evaluator, admission predicate, drop/reset, HTTP/custom overload responses) | `PARITY-017` |
| Client services | HTTP proxy Digest authentication | `I2PTunnelHTTPClientBase.java` | Implemented / static in §17 (RFC 7616 MD5/SHA-256, opt-in; Basic remains default) | `PARITY-017` |
| Client services | `targetForPort`, `spoofedHost.<port>`, `rejectInproxy`/`rejectReferer`/`rejectUserAgents`, `userAgentRejectList`, POST throttling, `startOnLoad`, per-tunnel start/stop | `I2PTunnel*.java` | Implemented / static in §17 and December 24/25/26 follow-ups (boolean UA filtering, disabled-by-default POST quotas with 300/1200/600 s defaults; typed TUI/Android start/stop, managed-profile v1-v4 create/edit/retire, reload/TLS/agent/gzip; no generic config writer or external INI editor; Java type aliases and acceptor ownership tokens). HTTP server-tunnel keep-alive and pipelined second-request policy implemented in `I2PHTTPServerSession` (`PROP-2061`) | `PARITY-DEC26-15..17`, `PARITY-019`/`PARITY-021`, `PROP-2049`, `PROP-2061` |
| Address book | Subscription merge never re-points an already-known name; bounded conflict accounting | `Daemon.java` merge path | Implemented / static | `SEC-028` |
| Address book | Subscription source list/add/remove with validation and atomic `subscriptions.txt` rewrite | `SubscriptionsBean.java` (functional equivalent) | Implemented / static (typed TUI and Android controls) | `PARITY-018` |
| I2PSnark | Whole-torrent tracker `left`, `event=completed` only after every piece is verified, 15-minute advertised interval floor, 30-minute failure cap | `TrackerClient.java` | Implemented / static | `SNARK-011` |
| I2PSnark | Session up/down rate limits, uploader slots/rotation, durable magnets, peer blame/CANCEL | `BandwidthManager.java`, `PeerCoordinator.java`, `MagnetState.java` | Partial: durable magnets, bounded eight-slot rotation and outgoing CANCEL/Fast rejection are implemented statically; layered bandwidth, advanced ranking and full Java differential remain pending | `SNARK-011` / `SNARK-012` / `CONT-017` / `CONT-040` |
| Administration | Bounded `BLOCKLIST`, `ADDRESSBOOK-SUBSCRIPTIONS` reads and typed `NETDB-BAN`/`NETDB-UNBAN`/`ADDRESS-SUB-ADD`/`ADDRESS-SUB-REMOVE` writes on the daemon-owned queue | Router console functional equivalent | Implemented / static (TUI and Android typed JNI); the full `BLOCKLIST` listing remains TUI-only | `PARITY-018` |

Deliberate decisions recorded by this increment:

- The blocklist matches router hashes unconditionally but matches addresses
  only when the published address itself is listed; an RI whose *every*
  published address is blocked is rejected at store time, while an RI with one
  blocked address is still usable through its other transports.
- The blocklist is validated at startup and may be replaced only through the
  explicit bounded `ADMIN BLOCKLIST-RELOAD` transaction, which validates a
  complete nonempty replacement and swaps the immutable snapshot; there is no
  automatic file watcher or generic file editor. Runtime bans are memory-only,
  bounded to 1024 entries and cleared by restart, matching the Java "ban until
  restart" semantics without inventing a persisted format.
- Hostnames in a blocklist file are skipped, never resolved: no DNS at startup
  and no hidden fetch. `:`-separated IPv6 literals are rejected because the
  last `:` is the reason separator; the Java `;` form is accepted. IPv6 ranges
  and country/GeoIP blocking are not implemented.
- Address-book merges keep any destination that existed before the merge
  (Java `Daemon.java`). Duplicate lines inside one source still follow
  last-wins; explicit operator add/replace/remove semantics are unchanged.
- Tracker announces keep two separate notions: local selection drives Seeding,
  promotion and the UI; the swarm is told the whole-torrent remainder and only
  receives `event=completed` after every piece is verified. Failure retries use
  a short internal ladder capped at 30 minutes, while tracker-advertised
  intervals are floored at 15 minutes.
- Administrative writes remain a closed typed set. They never accept a path,
  shell string or generic option; the only URL accepted is a validated
  `http(s)` subscription source. Android has dedicated typed JNI methods for
  subscription edits and router ban/unban; do not widen the torrent command
  allowlist or add a generic `ADMIN` bridge.
- No web console, JSP, plugin, shell service, update download or generic
  configuration writer was introduced or restored.

Deferred with reasons: Java supports URL/file-based manual reseed and reseed
proxy/URL editing, but openi2pd deliberately exposes only configured-source
single-flight reseed until a safe URL/file authority design is specified.
`filterDefinition` pre-accept semantics, Java differential vectors for Digest
and Snark layered bandwidth/ranking remain distinct work. Per-tunnel
start/stop is implemented; create/edit/restart remains absent. None of the deferred behavior
is claimed as equivalent.

Prepared regressions: `test-blocklist-parse`, `test-blocklist-enforce`,
`test-addressbook-merge`, extended `test-addressbook-admin`,
`test-torrents-tracker-schedule`, extended `test-torrents-priorities` and
`test-torrents-verify-parity`, plus `test-tui-protocol` coverage of the new
verbs and the `control-security-static` contract pins. No compiler, CTest,
sanitizer, fuzzer, device, live peer/tracker or workflow run exists for them.

## 14. netDb and LeaseSet continuation (2026-10-26, static)

A four-way audit of MetaLeaseSet/EncryptedLeaseSet/LeaseSet2, DatabaseLookup
reply keys and DatabaseSearchReply, RouterInfo freshness/persistence and netDb
concurrency closed the defects recorded in `.agents/audits/interoperability/INTEROPERABILITY.md`:
direct-garlic DatabaseLookup admission and the three-state DatabaseStore origin,
transport-RI flood admission, bounded queues/new-RI admission, durable and
filename-bound RouterInfo persistence with a shutdown flush, generation-based
replacement, non-creating profile selection, MetaLeaseSet canonicalisation
(header expiry = latest entry, zero revocations) and strict-newer encrypted-LS
replies.

Reply-key `0x12` is structurally parsed in the dirty worktree as the 32-byte
public key with no tag byte, but the encryptable reply remains deliberately
fail-closed: Java 2.14.1 has no sender/KDF and answers cleartext, and the
spec marks the derived form TBD. No non-normative KDF or cleartext fallback
is introduced; structural parsing is not a reply implementation claim.

Deferred with tracking: client-side MetaLeaseSet resolution, exploratory-pool
router garlic forwarding, encrypted replies for our own RI/EXPL lookups, Java's
probabilistic store pdrop and go-away RI, per-use stale-RI selection refresh,
throttle-map LRU eviction, `m_AcceptUpdates` memory ordering, asynchronous
reseed, local RouterInfo address-slot copy-on-write (SEC-025) and netDb pool
destruction order. Prepared regressions: `test-leaseset-encrypted-freshness`,
the rebuilt Meta vectors, `test-netdb-clove-origin`,
`test-netdb-router-admission`, `test-netdb-persistence`, extended
`test-netdb-store-lookup-hardening`, `test-netdb-stop-admission` and
`test-tunnel-dsm-policy`. No compiler, CTest, sanitizer, fuzzer, Java peer or
live floodfill run exists for them.

## 15. Tunnel, I2NP and garlic continuation (2026-10-26, static)

A four-way audit of tunnel construction, tunnel pools/timers, I2NP dispatch and
garlic routing closed the defects recorded in `.agents/audits/interoperability/INTEROPERABILITY.md`:
the build-record table bound (a real heap out-of-bounds write), fail-closed
record encryption with exact reply counts, transit build-request replay and
Java build expirations, one admission predicate for fresh selection and reuse,
pool build accounting with a failure ladder, persisted tunnel tests with
strikes, the custom-selector use-after-free, real far-end transport masks, a
bounded tunnel queue with a 45 s fragment window, the Java dispatcher expiry and
duplicate window, exact DeliveryStatus/DataMessage lengths, and the garlic
clove grammar, bounded destination queue, per-session state serialization and
destination-session lock inversion.

| Area | Java 2.14.0 reference | Local status | Task |
|---|---|---|---|
| Build record table / phony slot | `BuildRequestRecord.java`, `TunnelCreatorConfig.java` | Implemented / static — plan validated before any write, inbound clamps to `MAX_INBOUND_HOPS` | `TU-107` |
| Record encryption failure | `BuildRequestRecord.java` (`createRequestRecord`) | Implemented / static — `bool` + whole-record zeroing, reply count/length must match | `TU-108` |
| Transit build replay/expiry | `BuildHandler.java` | Implemented / static — 8 min decaying reply-key filter, 25 s relay / 60 s reply | `TU-109` |
| Peer reuse admission | `PeerManager.java`, `TunnelPool.java` | Implemented / static — shared predicate, failed/struck paths never reused | `TU-110` |
| Pool builds/tests | `TunnelPool.java`, `BuildExecutor.java`, `Tunnel.testJob` | Implemented / static — pending counted, 4/8 ladder, 3 strikes, 7.5–15 s deadline, 40 s activity skip | `TU-111` |
| Selector lifetime, masks, queue | `TunnelPool.java` custom selector, `FragmentHandler.java` | Implemented / static — owner pinned, real masks, 8192-entry queue, 45 s reassembly | `TU-112` |
| I2NP dispatch window/duplicates | `MessageValidator.java`, `DecayingHashSet.java` | Implemented / static — 90 s/240 s window, two-generation msgID+second filter | `I2NP-011` |
| Exact message lengths | `DataMessage.java`, `DeliveryStatusMessage.java`, `I2NPMessageImpl.java` | Implemented / static — null on overflow, exact lengths | `I2NP-012` |
| Clove grammar/session state | `GarlicMessageParser.java`, `RatchetSKM.java`, `ElGamalAESEngine.java` | Implemented / static — 1..32 cloves, per-destination replay filter, origin-aware allowlist, per-session state lock; 0x10 delay instruction skipped consistently in encrypt/decrypt; tunnel endpoints parse initial-fragment 0x04 extended options (`PROP-2053`) | `GAR-005` |
| Destination session locks | `RatchetSKM.java`, `ElGamalAESEngine.java` | Implemented / static — map snapshot outside `m_SessionsMutex` | `CONC-014` |

Deliberate decisions recorded by this increment:

- The build record byte layout, HKDF chain, ChaCha20 slot nonces and AEAD
  associated data are unchanged; only the *bounds* and failure handling moved.
  No wire or persisted format changed.
- A replayed transit build request is dropped, never answered twice, and the
  filter key (the derived reply key) is never logged. The filter lives for the
  lifetime of one `TransitTunnels` instance so a restart starts clean.
- Tunnel tests are timed per path (2.5 s/hop, 7.5 s floor, 15 s cap) rather
  than being recreated on every management tick; one lost test is treated as
  packet loss, three consecutive losses fail the tunnel. The strike counter is
  separate from the state machine so inbound traffic cannot clear it.
- The dispatcher window deliberately exempts `TunnelData` (the endpoint has its
  own IV-replay filter and inner-message expiration) and cloves (each
  destination keeps its own salted filter), and never re-checks the stricter
  per-hop tunnel window.
- ROUTER-mode ratchet cloves are rejected: this destination has no
  authenticated router forwarding path that could re-address and re-encrypt the
  clove, and sending it as cleartext would violate the anonymity contract.
- Garlic keys, decryption and tag state remain core-only. The IPC boundary was
  not widened: no garlic operation was added to `privsep/Protocol.h`.

Deferred/updated 2026-12-24: Java's probabilistic netDb store admission,
client MetaLeaseSet resolution, exploratory router garlic forwarding,
encrypted replies for our own RI/EXPL lookups, NTCP2 established-session
cap/12-byte options/full establisher-thread socket ownership (`NET-172`), SSU2
socket sharing (`SEC-025`) and Java's B1/B2/B3 payload-size normalisation
remain open; `TorrentsTunnel::InitTorrentFiles` disk-domain mutation was
closed statically by the disk plan/service commit split (`PROP-2065`) in
the December 25 continuation. Memory-pool
lifetime, SSU2 endpoint snapshots, RouterInfo address-slot COW, datagram
receiver lifetime and NTCP2 partial-length/handshake snapshot barriers were
closed statically by AUDIT-DEC24-03/04/06; a trailing historical paragraph
below is superseded by that audit.

Prepared regressions: `test-tunnel-build-records`,
`test-tunnel-peer-selector-lifetime`, `test-tunnelpool-build-backoff`,
`test-tunnelpool-test-timing`, `test-tunnelpool-reuse-policy`,
`test-transit-tunnel-build-replay`, `test-tunnel-endpoint-fragments`,
`test-tunnels-inbound-queue`, `test-i2np-dispatch-policy`,
`test-garlic-clove-policy`, extended `test-tunnel-dsm-policy` and
`test-tunnelpool-zero-hop`, the new `fuzz-i2np-policy` fuzzer (registered in
`tests/CMakeLists.txt` and `.github/workflows/validation.yml`) and the extended
`control-security-static` pins. No compiler, CTest, sanitizer, fuzzer, Java peer
or live tunnel run exists for them.

## 16. SAM, I2CP, streaming and datagram continuation (2026-10-26, static)

A four-way audit of the SAM bridge, the I2CP client, the streaming state machine
and Datagram1/2/3 closed the defects recorded in `.agents/audits/interoperability/INTEROPERABILITY.md`:
the SAM receive-port conflation, secret logging and unbounded control plane,
ACCEPT/FORWARD coexistence, 2.14.0 per-style subsession protocol, b33
resolution, BlindingInfo consumption with Java HostReply codes, I2CP admission
and read deadlines, LeaseSet create/send validation, the `AcceptStream`
use-after-free, duplicate-SYN resurrection and silent SYN drops, per-send
datagram framing, receiver protocol isolation and parser/session state races.

| Area | Java 2.14.0 reference | Local status | Task |
|---|---|---|---|
| SESSION CREATE ports | `SAMv3RawSession.java`, `SAMv3DatagramSession.java` | Implemented / static — `PORT` is the forward socket, `LISTEN_PORT` the receive port (default 0) | `SAM-122` |
| Control plane/secrets | `SAMHandlerFactory.java`, `SAMBridge.java` | Implemented / static — 64 sockets, 60 s HELLO, no idle close, no secret logging | `SAM-123` |
| STREAM ACCEPT/FORWARD | `SAMv3StreamSession.java`, `SAMv3Handler.java` | Implemented / static — mutual exclusion, ALREADY_ACCEPTING/TIMEOUT/I2P_ERROR, port scope; hostname HOST resolution bounded and asynchronous; SSL=true fails closed with I2P_ERROR (no plaintext fallback); forward acceptor cleanup on failure | `SAM-124` |
| Subsession protocol | `PrimarySession.java` | Implemented / static — `(STYLE, 17/19/20, port)` | `SAM-125` |
| Accept re-arm | `SAMv3StreamSession.java` | Implemented / static — queued ACCEPT re-armed per port | `SAM-126` |
| b33 names | `LookupDestJob.java`, `Blinding.java` | Implemented / static — explicit and implicit b33 | `I2CP-112` |
| BlindingInfo 42 | `ClientMessageEventListener.java` | Implemented / static — stored auth material reaches the encrypted-LeS request | `I2CP-113` |
| HostReply codes | `HostReplyMessage.java` | Implemented / static — 1/2/3/4/5/6 | `I2CP-114` |
| I2CP admission | `ClientManager.java` | Implemented / static — connection/session caps and async deadlines | `I2CP-115` |
| LeaseSet/send validation | `ClientMessageEventListener.java`, `CreateLeaseSet2Message.java` | Partial / static — CLS1 DSA-only fail-closed; CLS2 Meta/preference/key checks; status 14/10/11 | `I2CP-116` |
| Accept lifetime | `ConnectionHandler.java` | Implemented / static — heap sync state, token removal | `STR-113` |
| SYN replay/rejection | `ConnectionManager.java` | Implemented / static — recently-closed set + RESET | `STR-114` |
| Post-close/races | `Connection.java`, `PacketQueue.java` | Implemented / static — no data after close, locked handler/dispatch | `STR-115` |
| Datagram framing | `SAMDatagramSession.java` | Implemented / static — per-send version | `DG-111` |
| Receiver isolation | `I2PSessionDemultiplexer.java`, `PrimarySession.java` | Implemented / static — `(protocol, port)`, no promotion | `DG-112` |
| Parser state | `I2PSessionMuxedImpl.java` | Implemented / static — per-call options, locked (in)deflater/session, zero-signature rejection | `DG-113` |

Deliberate decisions recorded by this increment:

- `PORT` and `LISTEN_PORT` are distinct: a SAM client that only sets `PORT`
  forwards to that local port but advertises PORT_ANY on I2P. This matches Java
  and fixes `RAW RECEIVED`/`DATAGRAM RECEIVED` for the single-session form.
- No idle deadline is applied to an established SAM control connection. Java
  calls `setSoTimeout(0)` after HELLO, and clients legitimately park the session
  socket for hours; only HELLO and a partially received command line are
  bounded.
- SAM version bounds are compared numerically. An unparsable/empty bound yields
  NOVERSION like Java, but a negative bound is rejected instead of matching by
  Java's lexicographic accident; the divergence is pinned by `test-sam-version.sh`
  and the control-framing test.
- Datagram framing is a per-message property; the destination-wide version is
  only a default. A session's learned version is never mutated by an explicit
  send.
- Receiver keys are `(protocol, port)` with protocol 0 as the explicit
  catch-all. A port-specific registration is not promoted to the destination
  wildcard: delivering an unaddressed port to another subsession is a
  cross-subsession disclosure.
- BlindingInfo auth material is used for decryption only when it is exactly 32
  bytes (DH private key or PSK); other lengths are ignored rather than
  truncated, and key/secret bytes are never logged.
- A rejected streaming SYN follows `limitAction`: reset, silence, Java 429
  Denied, explicit local `http503`, or bounded custom bytes; ports 443
  force reset. The earlier historical note that these shapes were absent
  is superseded by the December 24 Streaming/IRC continuation below.
  TIME-WAIT/FIN retention remains open: the FIN is sent once and the
  stream is removed.

Deferred with tracking: streaming TIME-WAIT/FIN retention and
SYNACK-before-LeaseSet ordering, uploader/blame parity; CLS1 non-DSA key
installation; day-scoped BlindingInfo matching;
`TorrentsTunnel`'s shared session-version mutation; `ClientContext.cpp`
IRC option wiring; and every dynamic check.
The former 33–61 KiB direct datagram gap is addressed in the December 24
PROP-2041 entry below.

Prepared regressions: `test-sam-control-framing`, `test-sam-subsessions`,
`test-sam-version.sh`, `test-i2cp-b33-lookup`, `test-i2cp-blinding-info`,
`test-i2cp-session-lifecycle`, `test-streaming-accept-timeout`,
`test-streaming-accept-race`, `test-streaming-recently-closed`,
`test-streaming-overlimit-reset`, `test-streaming-sendstate`,
`test-datagram-dispatch`, `test-datagram-version-dispatch`, extended
`test-datagram-receiver-lifecycle`, `test-sam-datagram-framing` and the extended
`control-security-static` pins. No compiler, CTest, sanitizer, fuzzer, SAM
client, Java peer or workflow run exists for them.

## 17. Application-services continuation (2026-10-26, static)

A four-way audit of the HTTP/SOCKS proxies, client/server tunnels, reseeding,
`.i2p`/b32/b33 naming with the address book, and the auxiliary services
(BOB/I2PControl/NTP/UPnP) plus their administration surface closed the defects
recorded in `.agents/audits/interoperability/INTEROPERABILITY.md`: reflected content and outproxy
credential disclosure in proxy pages, non-http scheme forwarding, unsanitized
proxied responses, missing Digest and upstream deadlines, unbounded SOCKS
RESOLVE, server-tunnel connection leaks on stop, the absent `filterDefinition`
and pre-accept rejection seam, missing server-tunnel options and per-tunnel
control, the reseed peer-wipe/blocking/no-deadline lifecycle, the non-atomic
address book with ignored feed retractions, and the BOB/I2PControl/NTP/UPnP
trust gaps.

| Area | Java 2.14.0 reference | Local status | Task |
|---|---|---|---|
| HTTP proxy output/protocol | `I2PTunnelHTTPClient.java`, `I2PTunnelHTTPClientBase.java`, `HTTPResponseOutputStream.java` | Implemented / static — escaped pages, no URL echo, http(s)-only, response sanitization, Digest, deadlines | `PARITY-019` |
| SOCKS resolve/UDP relay | `SOCKS5Server.java`, `SOCKSUDP*.java` | Implemented / static — bounded SipHash cache, loopback replies, per-datagram UDP unwrap/wrap and bounded identity+port reply map; 0.0.0.0/:: associate bind hints accepted, non-I2P per-datagram targets refused; RESOLVE replies use Java's fixed BND.PORT=1 (`PROP-2048`) | `DG-114`, `SOCKS-101` |
| Server-tunnel teardown | `I2PTunnelServer.java` | Implemented / static — virtual teardown, forced/in-use stop, restart | `PARITY-019` |
| Access filters | `access/*`, `ConnectionManager.java` | Implemented / static — parser/evaluator, pre-accept drop/reset | `PARITY-017` |
| Server-tunnel options | `I2PTunnelHTTPServer.java` | Implemented / static — targetForPort/spoofedHost/reject*/POST/startOnLoad | `PARITY-019` |
| Tunnel control/admin | `TunnelController.java` | Implemented / static — name registry, Start/Stop, typed TUI/Android verbs | `PARITY-021` |
| Reseed lifecycle | `Reseeder.java`, `ReseedChecker.java` | Implemented / static — cancellable job, deadlines, no peer wipe, status, disable, redaction | `RS-107` |
| Address book | `AddressBook.java`, `Daemon.java`, `DeletedHosts.java` | Implemented / static — atomic no-follow writes, add/replace, feed retraction, bounds, 304, negative cache | `AB-106` |
| BOB | (not present at the 2.14.0 tag) | Implemented / static — loopback/UID, caps, `getkeys` opt-in, no operand logging | `SEC-029` |
| I2PControl | `AuthToken.java`, `JSONRPC2ExtendedError.java`, `NetworkSettingHandler.java` | Implemented / static — private local socket, JSON escaping, error objects, bounded bandwidth; knownpeers excludes self and NETWORK_STATUS uses Java ordinals (`PROP-2050`). Hashed password persistence implemented with native PBKDF2-HMAC-SHA256 artifact, legacy migration, token invalidation, SettingsSaved and delegated kind 14/class 21 (`PROP-2018`; not Java bcrypt) | `SEC-029` |
| NTP/UPnP | `NtpClient.java`, `RouterTimestamper.java`, `UPnP.java` | Implemented / static — reply validation/agreement, 3 h lease, same-host IGD refusal | `SEC-029` |
| TUI/Android admin | console functional equivalents | Implemented / static — typed verbs, screens, JNI bridges | `PARITY-021` |

Deliberate decisions recorded by this increment:

- Proxy pages never echo configured URLs or credentials; unsupported schemes
  are rejected with 403 before any destination resolution, and only
  `http`/CONNECT-`https` is proxied (a proxy cannot negotiate TLS for a plain
  request).
- Digest is opt-in (`httpproxy.auth.type=digest`); Basic stays the default and
  the existing constant-time path. `auth-int`, `-sess`, SHA-512-256 and
  `userhash` are rejected rather than half-implemented.
- `filterDefinition` denials are silent (`drop`) by default so a banned peer
  gets no confirmation; `limitAction=reset` opts into one signed RESET.
  Record counters are memory-only and reset on restart.
- A port-specific server tunnel may not own the destination-wide acceptor
  unless `defaultacceptor=true`; a stopped tunnel now actually closes its
  streams/sockets and can restart.
- Reseed never deletes cached peers from a downloaded bundle: a stale bundle
  imports its fresh entries and reports the stale ones. The blocking
  bootstrap remains for the first start; only administrative reseed is async.
- `ADDRESS-ADD` never re-points a name; `ADDRESS-REPLACE` is explicit. Feed
  `action=delete` only retracts names recorded as coming from that
  subscription, through a bounded sidecar that does not change `addresses.csv`.
- BOB is a legacy loopback-only extra, not a Java 2.14.0 feature; `getkeys`
  requires an explicit operator opt-in and BOB rejects non-loopback peers.
- The I2PControl local socket is treated as a security boundary: owned stale
  socket only, 0600, same-UID peer where the platform exposes credentials, and
  no arbitrary config writer (`AdvancedSettings` is not added).

Deferred with tracking: HTTP client keep-alive/pipelining, DCC rewriting
while CTCP/DCC stay disabled by default, UDP/torrent tunnels in the
start/stop registry, reseed `Date`-header/non-SU3 fallbacks, UPnP status in
TUI/Android, Windows local-socket peer credentials, IRC server option
wiring in `ClientContext.cpp`, and the es/ru/zh-Hans catalog entries for
the new TUI text (`I18N-004`).

Prepared regressions: `test-http-proxy-limits`, `test-proxy-auth`,
`test-socks-resolve`, `test-i2ptunnel-{stop,filter,targets}`,
`test-streaming-limitaction`, `test-reseed-{outdated-bundle,lifecycle,redaction,netid-url}`,
`test-addressbook-{actions,cache,persistence}`, `test-i2pcontrol-{json,socket}`,
`test-bob-command`, `test-upnp-mapping`, extended
`test-ntp-timesync-lifecycle`, `test-tui-protocol`, `test-sam-version.sh`,
`RuntimeAdminPolicyTest`, `RuntimeAdminParityTest` and the extended
`control-security-static` pins. No compiler, CTest, sanitizer, fuzzer, Gradle,
device, live proxy/tunnel/reseed/IGD/NTP/BOB/Java peer or workflow run exists
for them.

## 18. Full 2.14.0 subsystem re-audit (2026-10-31, static)

The audits below use the official `i2p-2.14.0` source pin
`3c98503c5f14efe7bdd783528ba7f621f12d8081`, inspected read-only with
`gh api`, plus the protocol specifications linked from
[`protocols/README.md`](../../../docs/protocols/README.md). Java sources were not copied,
vendored, built or executed. The comparison establishes source-level behavior,
not runtime interoperability. Each status remains pending manual CI and, where
applicable, controlled differential tests.

| Area | Verifiable Java reference | Local evidence and classification | Required regression / decision |
|---|---|---|---|
| NetDb lookup admission | [`FloodfillDatabaseLookupMessageHandler.createJob()`](https://github.com/i2p/i2p.i2p/blob/3c98503c5f14efe7bdd783528ba7f621f12d8081/router/java/src/net/i2p/router/networkdb/kademlia/FloodfillDatabaseLookupMessageHandler.java#L579-L598) drops EXPL/ANY before throttle charging on non-floodfills; direct EXPL/ANY from known floodfills is also refused. | `NetDb::HandleDatabaseLookupMsg()` (`libi2pd/NetDb.cpp`) has the corresponding ordering and local bounds. Compatible by static source comparison; Java peer differential pending. | Exercise both flag/origin combinations and prove a dropped request does not consume the budget. |
| NetDb go-away and store admission | [`FloodfillDatabaseLookupMessageHandler`](https://github.com/i2p/i2p.i2p/blob/3c98503c5f14efe7bdd783528ba7f621f12d8081/router/java/src/net/i2p/router/networkdb/kademlia/FloodfillDatabaseLookupMessageHandler.java) and [`KademliaNetworkDatabaseFacade`](https://github.com/i2p/i2p.i2p/blob/3c98503c5f14efe7bdd783528ba7f621f12d8081/router/java/src/net/i2p/router/networkdb/kademlia/KademliaNetworkDatabaseFacade.java) send a go-away RI when a node stops being floodfill and use probabilistic `LIMIT_ROUTERS` admission. | Missing/partial: local `NetDb` uses deterministic bounded admission and does not send the matching go-away RI on store acknowledgement/lookup responses. Keep deterministic caps until a source-backed policy preserves existing updates, reseed and hard bounds. | Differentially test demotion replies, store count around the limit, existing-key replacement, and bounded memory under churn. `PARITY-020`/`DB-127`. |
| Floodfill policy | [`FloodfillMonitorJob`](https://github.com/i2p/i2p.i2p/blob/3c98503c5f14efe7bdd783528ba7f621f12d8081/router/java/src/net/i2p/router/networkdb/kademlia/FloodfillMonitorJob.java#L102-L170) and [`FloodfillNetworkDatabaseFacade`](https://github.com/i2p/i2p.i2p/blob/3c98503c5f14efe7bdd783528ba7f621f12d8081/router/java/src/net/i2p/router/networkdb/kademlia/FloodfillNetworkDatabaseFacade.java) define `router.floodfillParticipant` as `true`, `false` or `auto`; hidden mode disables it and the default is automatic. | Missing: local `floodfill` is an explicit boolean defaulting to false. A direct alias would be misleading because Java's `auto` is a substantial runtime policy, not a boolean synonym. | Add a deterministic policy state-machine only as a separately scoped feature; test hidden override, explicit modes, restart/uptime, transport and network-health hysteresis. Do not silently map `auto` to false. |
| NTCP2 resource/ownership policy | Java router transport's established-session admission, 12-byte options and establisher/service socket lifecycle (see `NET-172` and [`INTEROPERABILITY.md`](../interoperability/INTEROPERABILITY.md)). | Partial: C++ lacks the same established-session cap and option negotiation; the exact-IP pending map is bounded but has a coarse expiry sweep, and initiation/close I/O ownership crosses threads. These are implementation/availability differences, not proven wire failures. | Add tests for admission saturation, option negotiation and descriptor close/send races before changing socket ownership. Keep deadlines on every handshake read. |
| Address-book feed actions | [Proposal 112](https://i2p.net/en/proposals/112-addressbook-subscription-feed-commands/) defines `sig`, `oldsig`, canonical signed command forms and actions including `adddest`, `addname`, `addsubdomain`, `changedest`, `update`, `remove` and `removeall`; pinned Java [`Daemon.java`](https://github.com/i2p/i2p.i2p/blob/3c98503c5f14efe7bdd783528ba7f621f12d8081/apps/addressbook/java/src/net/i2p/addressbook/Daemon.java) verifies signatures before mutation. | Implemented / static: `AddressBook.cpp` validates trimmed/lower-case `name=dest` canonical preimages with sorted properties, verifies `sig`/`oldsig` and stages signed commands in the explicit local review queue while preserving source-origin and tombstone checks. Origin equality alone is still never treated as authenticity. | Signed invalid/old-destination/cross-feed regressions are prepared in `test-addressbook-actions`/`test-addressbook-persistence`; signed Proposal 112/Java corpus and manual CI execution remain pending. `AB-107`. |
| Subscription administration | Pinned Java [`SubscriptionList.java`](https://github.com/i2p/i2p.i2p/blob/3c98503c5f14efe7bdd783528ba7f621f12d8081/apps/addressbook/java/src/net/i2p/addressbook/SubscriptionList.java) and [`SubscriptionsBean.java`](https://github.com/i2p/i2p.i2p/blob/3c98503c5f14efe7bdd783528ba7f621f12d8081/apps/susidns/src/java/src/i2p/susi/dns/SubscriptionsBean.java#L97-L159) persist subscription metadata and request a naming-service refresh after edits. | Functionally implemented through bounded TUI requests and Android AddressBook typed JNI/service-worker calls. It intentionally does not provide a generic text-file editor or Java web UI. | Test add/remove/duplicate/invalid URL, persistence failure and refresh semantics; Android policy tests exist, Gradle/device validation remains pending. `PARITY-018`. |
| Manual reseed administration | Java [`ConfigReseedHandler`](https://github.com/i2p/i2p.i2p/blob/3c98503c5f14efe7bdd783528ba7f621f12d8081/apps/routerconsole/java/src/net/i2p/router/web/helpers/ConfigReseedHandler.java#L25-L108) accepts a user URL or uploaded ZIP/SU3; [`Reseeder.java`](https://github.com/i2p/i2p.i2p/blob/3c98503c5f14efe7bdd783528ba7f621f12d8081/router/java/src/net/i2p/router/networkdb/reseed/Reseeder.java#L180-L260) imports bundles. | Partial by design: native administration exposes configured-source, single-flight reseed. User-selected paths/URLs and the Java proxy/URL editor are absent; an unsigned ZIP can inject RouterInfos and arbitrary path/URL authority is not exposed. | Keep the bounded action. Any SAF import or URL-selection feature needs a separate trust/authority design and signed/unsigned fixture policy; do not add arbitrary strings to generic admin IPC. `RS-108`. |
| Tunnel lifecycle administration | Pinned Java [`TunnelController`](https://github.com/i2p/i2p.i2p/blob/3c98503c5f14efe7bdd783528ba7f621f12d8081/apps/i2ptunnel/java/src/net/i2p/i2ptunnel/TunnelController.java#L415-L442) implements start and stop. | Per-tunnel start/stop is implemented statically in daemon-owned TUI and Android typed operations; create/edit/restart remains absent. The prior note that start/stop needed an owner-context contract is obsolete. | Test stopped/in-use/restart and shutdown races through the typed queue; Java `restartTunnel()` remains distinct work if requested. `PARITY-019`/`PARITY-021`. |
| Android live router controls | Java router console config handlers apply bandwidth and share changes to the running router. | Implemented / static: Android Runtime admin now invokes dedicated, bounded JNI methods on the service worker for transit, bandwidth and share; the native daemon validates the same closed inputs and queues the existing typed operations. It does not persist preferences or expose a generic config writer. | Manual Android CI/device validation remains pending for accepted values, rejection, stopped-router behavior and lifecycle races. `PARITY-022`. |
| I2PSnark durable magnets | Pinned Java [`SnarkManager.saveMagnetStatus()`](https://github.com/i2p/i2p.i2p/blob/3c98503c5f14efe7bdd783528ba7f621f12d8081/apps/i2psnark/java/src/org/klomp/snark/SnarkManager.java#L2403-L2445) stores magnet identity, tracker hints, display name and run state per infohash. | Implemented / static: `TorrentMagnetState` preserves bounded identity, hints, name and pause; startup policy gates recovery and retires fallback only after durable metainfo/settings. | Validate crash windows, malformed-policy rejection and duplicate pause/hint merging. No wire or metainfo change. `CONT-017`; broader `SNARK-012` remains open. |
| I2PSnark upload and bandwidth policy | Pinned Java [`PeerCoordinator`](https://github.com/i2p/i2p.i2p/blob/3c98503c5f14efe7bdd783528ba7f621f12d8081/apps/i2psnark/java/src/org/klomp/snark/PeerCoordinator.java#L826-L838) gates unchokes and caps each torrent at eight uploaders; [`BandwidthManager`](https://github.com/i2p/i2p.i2p/blob/3c98503c5f14efe7bdd783528ba7f621f12d8081/apps/i2psnark/java/src/org/klomp/snark/BandwidthManager.java#L45-L68) coordinates global, torrent and peer limits. | Partial: `UploadSlotPolicy` rotates at most eight grants on service events, handles vacancies and stopped torrents. Layered bandwidth and Java ranking are absent; router-wide Android settings do not supply torrent shaping. | Validate prepared slot/ledger controls; implement layered token budgets and advanced ranking separately. `CONT-040` / `SNARK-012`. |

The user-visible administration surfaces remain the ncursesw/Win32 TUI and
Android Material 3/Java 25. Java source is behavioral evidence only: do not
add a desktop JVM, copy JSP/HTML/JavaScript, expose an administrative web
server, or broaden the typed control boundary to arbitrary paths, URLs or
configuration writes.

## I2CP ownership and native torrent RPC continuation

CONC-032 implements native I2CP listener lifecycle barriers and pre-session
connection cleanup. Its dedicated jthread/shared executor and retained-session
regressions are implemented statically, pending CI; no new protocol parity is
claimed. CONC-026 serializes destination factory selection/start while keeping
Stop/reload coordination open. CONT-008 makes existing metainfo comment and
creator values available over optional native RPC, with invalid display text
omitted while original metainfo bytes remain intact. Peer comment/rating
exchange remains a separate capability.

## Magnet metadata and Android restart continuation

CONT-010 adds shared multi-peer BEP 9 assembly and bounded ownership/recovery
instead of retaining a full metadata buffer in each peer. AND-024 replaces the
Android restart busy-wait with a generation-fenced continuation and cancellation.
Both are Implemented / static with prepared regressions; manual compilation,
wire/JNI/device and sanitizer evidence remain pending. This does not close
endgame/CANCEL, durable magnet recovery, global privilege separation or the
ServiceAcceptor admission/reentrant-handler lifecycle task CONC-023.

## Durable recovery and control ownership continuation

CONT-017 adds native unresolved magnet recovery records and duplicate hint
merging while preserving administrative pause. The bounded startup and
durability protocol is specified in [local state](../../../docs/torrent/local-state.md).
SNARK-012 remains open for advanced peer policy, shaping, endgame and CI
evidence. CONT-016 observes cancellation at SAF metadata read boundaries and
serializes process-local grant retirement; this does not interrupt a provider
already blocked inside a read or coordinate external grant writers.
CONT-018 fixes duplicate SAM registration ownership without adding a new
protocol facility. These capabilities remain pending manual CI compilation,
regressions and device/live interoperability evidence.

## Transport fail-closed and torrent availability continuation (2026-11-04, static)

SSU2 PeerTest, HolePunch, TokenRequest and Retry now refuse to transmit after
an AEAD failure, and the parser rejects a frame larger than
`SSU2_MAX_PACKET_SIZE` before stack-buffer sizing. Ed25519/RedDSA encoder
failures zero the complete output. X25519 is a required provider capability
probed with a real key generation. The native torrent client throttles routine
resume persistence to 120 seconds while retaining immediate stop, removal,
completion and shutdown saves, exposes a clamped `piecesAvailable` union, fails
closed when a promoted `.part` is missing, and the TUI classifies torrent
status by exact token. Datagram Stop releases queued messages. These changes
are Implemented / static; manual compilation, CTest, sanitizer, live-peer and
device evidence remain pending. Endgame/CANCEL, serving slots, BEP 12 tiers,
bandwidth shaping and incoming DHT announce `port`/`implied_port` handling
remain open. Outgoing DHT `announce_peer` publishes `port = TORRENT_PORT`
(6881) with the seed bit; Java differential behavior for incoming
`port`/`implied_port` remains pending.

## Executor, verification and SAF continuation (static)

The native service wrapper now retains idle work until explicit stop and
supports admitted-work draining across thread startup. NTP publishes work
before launch and retires stale queued work after join. Torrent recheck uses
weak queue ownership and computes selected completion on its service thread.
Data-storage requests retire a channel after uncorrelated replies rather than
letting later requests consume stale responses.

Android temporary document operations now share bounded process-wide URI
leases, including overlapping retired/current services and payload detach or
failed-selection rollback. Existing modes are preserved. These changes are
Implemented / static with regressions prepared; native compilation, sanitizer,
JVM and device validation remain pending manual CI. They do not complete
network/router privilege separation, endgame scheduling or upload-slot parity.

## Bounded serving and creation continuation (static)

Cold torrent serving now reserves disk work before enqueue and retains that
reservation through logical cancellation/removal. Private whole-piece
verification protects shared cache state before block publication. This
advances serving/CANCEL safety while upload-slot choice and download endgame
remain incomplete. Android creation separately budgets retained UTF-8 paths
and provider authority text; JNI repeats the aggregate path bound before copy.
The logger re-arms startup publication for each writer, and NTCP2's first
64-byte request read now has its own deadline. Native/JVM/device regressions
are prepared; all changes remain static and pending manual CI evidence.

## Upload fairness and Android form authority (static)

The native engine now limits interested upload peers to eight, fills vacancies
without displacing incumbents and rotates the cohort after 30 seconds at the
next service event. This implements bounded native fairness; Java's adaptive
bandwidth and reciprocity policy, download endgame and global retained-cache
accounting remain open. Choke cancels queued/read publication and sends Fast
rejections without prematurely releasing physical load reservations.

Android administrative and torrent forms capture view/session authority when
opened and revoke it before view teardown. Nested torrent forms retain bounded
registrations. Prepared JVM/device regressions do not establish device or
Java 25 toolchain validation; all new behavior remains Pending CI.

## 9f2934f8 evidence and subsequent local continuation

Android DisplayText passes three JVM tests and confirmation authority passes
thirteen at the executed revision. The device lane remains skipped and Lint
retains fourteen warnings. Torrent verification parity passes the executed
sanitizer suites; this is scoped regression evidence, not complete I2PSnark
feature parity. Subsequent HAVE_NONE/BITFIELD state and direct bandwidth
sampling changes are Implemented / static, Pending CI compilation / Pending
CI tests. POSIX child-stop phase budgets likewise require new CI evidence;
router-wide privilege separation remains incomplete.

## December 21 follow-up approval

These 120 approved work items use the 2.14.1 source at
a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7 and native baseline
5d09feff0775743fe0a7159b20db91cd503b148f. For reused IDs the state
describes the additional work only. See [progress](../../tracking/PROGRESS.md)
for subsequent changes. References include related earlier proposals.

| ID | Scope | Priority | Initial | Related IDs | At approval |
|---|---|---|---|---|---|
| PROP-003 | Adapt NTCP2 idle expiry to occupancy | P2 | Partial | — | Pending |
| PROP-005 | Cross-check SSU2 MTU and migration | P2 | Unverified | — | Pending |
| PROP-006 | Schedule SSU2 datagrams under bandwidth pressure | P1 | Partial | — | Pending |
| PROP-007 | Decouple path diversity from reserved address filtering | P1 | Partial | — | Pending |
| PROP-008 | Adapt concurrent builds to response times | P2 | Partial | — | Pending |
| PROP-009 | Avoid redundant RouterInfo sweeps | P2 | Different | — | Pending |
| PROP-010 | Scale RouterInfo expiry with excess occupancy | P2 | Different | 009 | Pending |
| PROP-012 | Require health checks before floodfill promotion | P2 | Partial | — | Pending |
| PROP-108 | Provide overload responses | P2 | Partial | — | Pending |
| PROP-109 | Import filter rules | P1 | Partial | — | Pending |
| PROP-302 | Verify complete hybrid exchanges | P0 | Partial | — | Pending |
| PROP-304 | Explain effective capabilities | P2 | Partial | — | Pending |
| PROP-401 | Measure interval series | P1 | Partial | — | Pending |
| PROP-402 | Extend GetRate | P2 | Partial | 401 | Pending |
| PROP-403 | Filter events | P2 | Partial | — | Pending |
| PROP-404 | Observe queues and execution | P1 | Partial | — | Pending |
| PROP-405 | Roll back configuration | P1 | Partial | — | Pending |
| PROP-406 | Explain connectivity | P2 | Partial | — | Pending |
| PROP-407 | Inspect per-destination pools | P2 | Partial | 008, 405 | Pending |
| PROP-408 | Filter netDb views | P2 | Partial | — | Pending |
| PROP-409 | Explain profile decisions | P2 | Partial | — | Pending |
| PROP-410 | Measure temporary concentration | P3 | Partial | — | Pending |
| PROP-411 | Manage LeaseSet credentials | P1 | Partial | 504 | Pending |
| PROP-412 | Persist family membership | P3 | Partial | 301, 405 | Pending |
| PROP-413 | Report trust expiry | P2 | Partial | — | Pending |
| PROP-414 | Cancel imports | P2 | Partial | 013, 701, 703 | Pending |
| PROP-415 | Export filtered bootstrap records | P3 | Partial | — | Pending |
| PROP-416 | Diagnose individual components | P2 | Partial | — | Pending |
| PROP-417 | Delegate log rotation | P2 | Partial | — | Pending |
| PROP-418 | Guide connection setup | P2 | Partial | 006, 405, 406 | Pending |
| PROP-419 | Adapt dashboard layout | P3 | Unverified | — | Pending |
| PROP-420 | Search by origin | P2 | Partial | — | Pending |
| PROP-421 | Confirm restart completion | P2 | Partial | — | Pending |
| PROP-501 | Supervise independently | P1 | Partial | 404 | Pending |
| PROP-502 | Monitor pressure and caches | P1 | Partial | — | Pending |
| PROP-503 | Delegate TCP | P1 | Partial | — | Pending |
| PROP-504 | Close direct write paths | P1 | Partial | — | Pending |
| PROP-505 | Reserve OpenBSD workers | P1 | Unverified | — | Pending |
| PROP-506 | Deliver Windows logs | P1 | Partial | — | Pending |
| PROP-507 | Delegate Windows storage | P1 | Partial | 504, 506 | Pending |
| PROP-508 | Reconnect Android clients | P2 | Unverified | — | Pending |
| PROP-509 | Sign by purpose | P1 | Partial | 301, 504 | Pending |
| PROP-510 | Verify SU3 in portable workers | P2 | Partial | 013, 701, 703 | Pending |
| PROP-602 | Expand editable profiles | P1 | Partial | 603 | Pending |
| PROP-603 | Recover after reload | P1 | Partial | — | Pending |
| PROP-604 | Recover interrupted retirement | P1 | Unverified | 602 | Pending |
| PROP-605 | Manage shared UDP | P2 | Partial | — | Pending |
| PROP-606 | Handle large tunnel batches | P2 | Partial | 605 | Pending |
| PROP-607 | Rotate listener TLS | P2 | Partial | — | Pending |
| PROP-701 | Delegate trust reads | P1 | Partial | — | Pending |
| PROP-801 | LeaseSet publication attempt identity | P0 | Partial | — | Pending |
| PROP-802 | Fail closed on LeaseSet wrapping failure | P0 | Partial | 801 | Pending |
| PROP-803 | Full I2NP header checksum | P1 | Partial | — | Pending |
| PROP-804 | Per-neighbor build requests | P1 | Absent | — | Pending |
| PROP-805 | Per-neighbor transit quotas | P1 | Absent | 804 | Pending |
| PROP-806 | Observed peer performance | P2 | Different | 007 | Pending |
| PROP-807 | Established SSU2 admission | P1 | Partial | — | Pending |
| PROP-808 | Adaptive SSU2 tokens | P2 | Different | 807 | Pending |
| PROP-809 | Bounded SSU2 close replies | P2 | Partial | 807 | Pending |
| PROP-810 | SSU2 delivery-based congestion | P2 | Different | 005 | Pending |
| PROP-811 | Transport cost and capacity | P2 | Different | 807 | Pending |
| PROP-812 | Floodfill network diversity | P1 | Different | — | Pending |
| PROP-813 | Iterative DSRM candidates | P1 | Partial | — | Pending |
| PROP-814 | Negative lookup cache | P2 | Partial | — | Pending |
| PROP-815 | Executor pressure admission | P1 | Partial | — | Pending |
| PROP-816 | Offline country lookup | P3 | Absent | — | Pending |
| PROP-817 | Transactional blocklist reload | P2 | Partial | — | Pending |
| PROP-818 | Independent RouterInfo propagation check | P1 | Partial | — | Pending |
| PROP-819 | Reseed after long outages | P3 | Different | 013 | Pending |
| PROP-901 | Deferred HostReply identity | P0 | Different | — | Pending |
| PROP-902 | Preserve I2CP send expiry | P0 | Partial | — | Pending |
| PROP-903 | SendMessageExpires options | P1 | Partial | 902 | Pending |
| PROP-904 | Local LS2 service records | P1 | Absent | — | Pending |
| PROP-905 | SAM naming options | P1 | Partial | — | Pending |
| PROP-906 | SAM ping correlation | P2 | Partial | — | Pending |
| PROP-907 | Streaming ping payload | P2 | Partial | — | Pending |
| PROP-908 | Streaming estimate reuse | P3 | Different | — | Pending |
| PROP-909 | POST and PUT budgets | P1 | Partial | — | Pending |
| PROP-910 | HTTP outproxy selection | P2 | Different | — | Pending |
| PROP-911 | Separate CONNECT outproxies | P2 | Partial | 910 | Pending |
| PROP-912 | HTTP proxy accounts | P1 | Partial | — | Pending |
| PROP-913 | SOCKS over I2P | P1 | Partial | — | Pending |
| PROP-914 | Negotiated HTTP compression | P3 | Partial | — | Pending |
| PROP-915 | User agent profiles | P3 | Different | — | Pending |
| PROP-916 | SAM RAW UDP capacity | P1 | Partial | — | Pending |
| PROP-917 | SAM datagram delivery options | P1 | Partial | 902, 903 | Pending |
| PROP-918 | Reject malformed SAM UDP options | P0 | Different | — | Pending |
| PROP-919 | SAM credential rotation | P2 | Partial | 103 | Pending |
| PROP-920 | Private address book | P2 | Different | — | Pending |
| PROP-921 | Reverse alias lookup | P2 | Absent | 111 | Pending |
| PROP-922 | Address notes | P3 | Absent | — | Pending |
| PROP-923 | Review hosts imports | P2 | Partial | — | Pending |
| PROP-924 | Filtered hosts export | P2 | Partial | — | Pending |
| PROP-925 | Offline signature monitoring | P2 | Partial | 208 | Pending |
| PROP-926 | Idle client reduction | P1 | Partial | — | Pending |
| PROP-1001 | Private magnet suppression | P0 | Different | — | Pending |
| PROP-1002 | Web seed padding | P1 | Absent | — | Pending |
| PROP-1003 | Piece memory budget | P1 | Different | — | Pending |
| PROP-1004 | Disk capacity preflight | P1 | Absent | — | Pending |
| PROP-1005 | Metadata bandwidth accounting | P1 | Partial | — | Pending |
| PROP-1006 | Adaptive peer limits | P1 | Partial | — | Pending |
| PROP-1007 | Exclusive payload reservation | P0 | Partial | — | Pending |
| PROP-1008 | Startup restoration policy | P2 | Partial | — | Pending |
| PROP-1009 | Durable transfer budgets | P2 | Partial | — | Pending |
| PROP-1010 | Verification progress | P2 | Partial | — | Pending |
| PROP-1011 | Atomic tracker edits | P2 | Partial | — | Pending |
| PROP-1012 | Batch file priorities | P2 | Partial | — | Pending |
| PROP-1013 | Collection search and sort | P2 | Partial | — | Pending |
| PROP-1014 | Public magnet sources | P2 | Partial | 1001 | Pending |
| PROP-1015 | Infohash import | P2 | Absent | — | Pending |
| PROP-1016 | Web seed selection | P2 | Partial | — | Pending |
| PROP-1017 | Protocol penalty expiry | P2 | Different | — | Pending |
| PROP-1018 | Optional transfer dates | P3 | Partial | — | Pending |
| PROP-1019 | Separate ratings and text | P3 | Partial | — | Pending |
| PROP-1020 | Named tracker catalog | P3 | Partial | — | Pending |
| PROP-1021 | Android SAF import queue | P3 | Partial | — | Pending |
| PROP-1101 | I2PControl log redaction | P1 | Different | — | Pending |
| PROP-1102 | Long-term graphs | P2 | Partial | 401 | Pending |
| PROP-1103 | Optional local mail client | P3 | Absent | — | Pending |
| PROP-1104 | Disconnect banned peers | P1 | Partial | — | Pending |

### Follow-up implementation evidence

The table above freezes the state at approval. Each suffix in
[progress](../../tracking/PROGRESS.md#first-parity-batches) names a proposal from
this register. Later rows extend earlier work on the same ID. The
[run ledger](../ci/parity-december.md) records independent checkouts.

There are implementation changes for all 120 IDs. Full parity remains
open. In particular, PROP-302 compares state and block codecs rather
than complete live transports. PROP-503 and PROP-504 leave network
and filesystem authority in the core. PROP-417 has two append-only
slots on POSIX. PROP-1103 is a limited optional mail client and
requires trusted local tunnels. Preserve the individual limits in
the ledger when planning an upgrade or changing defaults.

## Native audit continuation (2026-12-21)

A read-only re-audit compared openi2pd at `6f9f20369` (including the
later managed-idle work in `e739a0840`) with I2P Java `i2p-2.14.1`
(`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`) and the post-tag master
tip `a17a449bd1fbea25a41afcc1402e5839556e21ef` (classified separately).
The post-tag changes are not part of the 2.14.1 stable target. The
following proposals were approved from that audit. All statuses below
are source-level until the manual CI jobs run on the published
revision.

| ID | Operation | Priority | Initial | Integrate after | Status |
|---|---|---|---|---|---|
| PROP-1201 | Apply managed client/proxy idle thresholds through profiles | P1 | Absent | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1202 | Confine Linux log-worker filesystem reads | P0 | Partial | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1203 | Bound the netDb LeaseSet cache by role | P1 | Absent | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1204 | Bound netDb maintenance latency and run offline maintenance | P1 | Partial | 1203 | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1205 | Accept legacy BEP 27 string private markers | P1 | Different | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1206 | Align torrent metadata resource limits with Java | P1 | Different | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1207 | Validate Alice signatures on Bob SSU2 PeerTest msg 1 | P1 | Different | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1208 | Enforce forced-firewalled SSU2 network status | P1 | Partial | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1209 | Validate UPnP addresses and own only our mappings | P1 | Partial | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1210 | Parse ordinary address-book properties and canonicalize signed entries | P1 | Partial | — | Verified ordinary properties with UTF-16 order/persistence/passive semantics in dirty worktree (STORE-4502/REG-0496); Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1211 | Publish read-only clock/NTP diagnostics in TUI and Android | P2 | Absent | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1212 | Honor SAM STREAM direction and unknown-command replies | P1 | Partial | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1213 | Complete I2CP bandwidth-limit and conditional date replies | P2 | Partial | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1214 | Reject nonzero-seq SYNs and bound compressed Streaming input | P1 | Partial | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1215 | Synchronize Windows supervisor lifecycle and channel access | P1 | Partial | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1216 | Fail closed on LeaseSet2 client-auth HKDF errors | P0 | Different | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1217 | Round-trip probe Ed25519 and key ECIES sessions by type | P1 | Partial | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1218 | Reject expired or not-yet-valid reseed trust certificates | P1 | Partial | — | Implemented / static; Pending CI compilation; Pending CI tests |
| PROP-1219 | Reconcile security, parity and dormant design documentation | P1 | Partial | — | Implemented / static; Pending CI documentation checks |
| PROP-1220 | Localize Android payload-storage status tokens | P1 | Missing | — | Implemented / static; Pending CI compilation; Pending CI tests |

The audit also recorded candidates left outside this implementation
increment: non-floodfill DatabaseLookup replies and go-away RouterInfo,
LeaseSet receipt/client-subDB separation, reverse blind-data cache and
client-side MetaLeaseSet resolution,
Sybil analysis, client-side destination negative cache, layered
torrent bandwidth policy, creation metadata options, the Android
first-run wizard, and broader Android/TUI diagnostic pages. They remain
implementation or policy decisions rather than validated features; no
completion is claimed for them here. RSA signing/key generation is
implemented statically (PROP-2003) but still awaits manual CI and a
Java-generated key/signature vector. Secret-blinded b33/I2CP support is
implemented statically under `PROP-2004`; see the section below.

## December 22 follow-up to PROP-1213

The I2CP reply now preserves independent inbound and outbound burst
credit even when one budget is still uninitialized. Normal startup
currently configures equal credits. See the [source comparison](../interoperability/INTEROPERABILITY.md).
Implemented / static, Pending CI compilation and Pending CI tests.
This change does not establish full client protocol parity.

## December 24 I2PControl parity continuation (PROP-2017, static)

Read-only comparison with Java 2.14.1
`RouterManagerHandler`, `RouterInfoHandler` and `NetworkSettingHandler`
added `Restart` and `RestartGraceful` to `RouterManager` through the
existing supervised daemon restart primitive. Both methods atomically
reserve the published generation and start the daemon-owned drain
before returning success; a duplicate, stopped, already-draining or
unsupported request returns an error instead of a delayed
acknowledgement. The control service no longer uses the shared
shutdown timer for restart. The update check/install methods remain
deliberately absent under `PROP-2011`.

`RouterInfo` now exposes `i2p.router.netdb.fastpeers` and
`i2p.router.netdb.highcapacitypeers` as bounded NetDb/profile counts and
`i2p.router.netdb.isreseeding` as a JSON boolean from the live reseed
job. Fast peers count existing non-creating profiles whose tunnel
performance tier is `Fast`; high-capacity peers count non-self,
reachable stored RouterInfos advertising high or extra bandwidth. The
scan is bounded to 1024 entries and never creates or loads a profile.

`NetworkSetting` now returns `SettingsSaved` and `RestartNeeded` JSON
booleans with Java field names. All writes are runtime-only in native
code: `SettingsSaved` and `RestartNeeded` stay false, and a restart
reverts to the configured values. `i2p.router.net.bw.share` validates a
closed 0..100 integer, applies through a nonblocking typed daemon share
enqueue, and queries the live `RouterContext` atomic share ratio.
`i2p.router.net.bw.in` and `.bw.out` keep their bounded runtime
bandwidth handling and query semantics. `i2p.router.net.ntcp.port`,
`i2p.router.net.ssu.port` and `i2p.router.net.upnp` query the actual
native `ntcp2.port`, `ssu2.port` and `upnp.enabled` configuration, but a
changed value is refused because native configuration is startup-only
and has no safe persisted runtime writer. Every request is validated
into a staged plan before mutation; invalid combinations leave live
bandwidth/share state unchanged, and share-enqueue failure rolls back a
staged bandwidth change. The async share enqueue accepts queued and
accepted outcomes without returning a failure after execution may have
started; queue-full/unavailable failures return before execution.
Java hostname, autoip, detectedip and laptop-mode keys have no native
equivalent and remain unsupported; `AdvancedSettings` and generic
configuration writes remain absent.

Prepared regression: `test-i2pcontrol-parity` covers method names,
restart refusal/reservation/double-request states, NetDb field names and
JSON types, the closed setting table, share getter roundtrip,
transactional invalid combinations, async/accepted share classification,
share/port/boolean validation, invalid operands and response booleans.
It exercises shared production header helpers and the live RouterContext
atomic share accessor; it does not start the TLS service, daemon, NetDb
or admin queue. Status: Implemented / static; Pending CI compilation;
Pending CI tests. No compiler, CTest, sanitizer, live control client or
Java peer was run.

## December 24 secret-blinded b33/I2CP continuation (PROP-2004, static)

Read-only comparison with Java 2.14.1 `Blinding.java` generateAlpha(),
`BlindingInfoMessage.java` and `LookupDestJob.java` added optional
blinding-secret support. `BlindedPublicKey` accepts an explicit secret,
appends its UTF-8 bytes to the eight-byte date before HKDF exactly as
Java does, rejects a `FLAG_SECRET` b33 without a usable secret, exposes
`HasSecret()`/`RequiresSecret()`, emits/parses FLAG_SECRET canonically
and wipes owned secret bytes on replacement/destruction. `i2cp.leaseSetSecret`
is parsed as bounded base64 UTF-8 text (C0/DEL/C1 controls and invalid
UTF-8 rejected, operand never logged), stored in destination publication
state and threaded into `LocalEncryptedLeaseSet2` signing, store-hash
calculation and I2CP encrypted-LeaseSet validation. I2CP BlindingInfo
now uses the secret for alpha/store-key derivation while keeping the
32-byte DH/PSK auth key separate; HostReply returns SecretRequired,
KeyRequired or SecretAndKeyRequired matching Java's result codes.

Prepared regression `test-blinding-secret` covers reference alpha
formulas (no secret, UTF-8 secret, wrong/empty/oversized secret), b33
flag round trips, i2cp.leaseSetSecret base64/bounds/control rejection
and log redaction, encrypted LeaseSet2 store-hash/decrypt separation,
and I2CP auth-vs-secret/HostReply result separation. `test-i2cp-b33-lookup`
covers AddressBook secret lookup/redaction, `test-sam-control-framing`
covers SAM secret/auth resolution, `test-clientcontext-registry` covers
config forwarding, and `tools/test-tools-regressions.cmake` covers the
new `--secret-file` paths. `ClientContext.cpp` forwards tunnel/proxy/
shared `i2cp.leaseSetSecret`, AddressBook resolves secret-bound b33 via
the shared BlindingInfo registry, SAM rebinds secrets separately from
the 32-byte auth key, I2CP BlindingInfo publishes to the router-wide
store, tools accept bounded `--secret-file` with wiping/redaction, and
command-line `*.leaseSetSecret`/`*.leaseSetPrivKey` operands are refused.
Status: Implemented / static; Pending CI compilation; Pending CI tests.
No compiler, CTest, sanitizer, live I2CP/Java peer or device run exists.

## December 24 address-book IDN and subscription cadence (PROP-2020, PROP-2021, static)

Read-only comparison with Java 2.14.1 `AddressBean.toASCII`/`toUnicode`
and `AddressBook.isValidKey` guided the bounded RFC 3492 label helper
in `libi2pd_client/AddressBook.*`. `idn::EncodeLabel`, `idn::DecodeLabel`
and `idn::IsValidLabel` accept canonical lower-case ASCII `xn--`
labels (for example `xn--bcher-kva.i2p`) and reject malformed,
non-canonical, overlong, control, bidi-control and mixed-direction
labels. Ordinary ASCII labels still reject any doubled hyphen; the
reserved `proxy`, `router` and `console` names, `.b32.i2p`/exact
`b32.i2p`, `.b33.i2p` and 52-character final-label rules remain in
force. Lookup, add, merge, private and administrative paths share the
same canonical lower-case `xn--` key handling and retain existing
conflict precedence. The core validator keeps rejecting raw Unicode
(Java `AddressBook.isValidKey` does the same); the exported host/display
helpers provide SusiDNS-style conversion and safe Unicode display for
future callers without changing stored ASCII names.

Subscription cadence adds the bounded typed option
`addressbook.updateintervalhours` (1..168 hours, default 12, rejected
by `Config::Finalize` outside bounds). Per-subscription last-fetched
Unix timestamps are persisted in a private atomic sidecar next to the
per-subscription ETag records using the existing delegated
`AddressEtag` artifact writer; the sidecar leaf is a canonical base32
digest of a fixed domain and the resolved subscription identity, and
is parsed with a strict 64-byte bound. Corrupt, future-dated, oversized
or symlinked/foreign sidecars are ignored so the source is treated as
due rather than suppressing fetches. Automatic timer selection fetches
only subscriptions whose configured interval elapsed, re-arms for the
earliest remaining due time, keeps the initial default-subscription
bootstrap and 5-minute retry ladder (capped by the configured interval),
keeps 304 validators and retry reset while refreshing the fetch
timestamp, and still performs one prompt fetch for an explicitly added
source.

Prepared regressions: `test-addressbook-idn` (Punycode vectors, round
trip, malformed/overlong/control/bidi rejection, canonical storage and
merge conflicts) and `test-addressbook-subscription-cadence` (interval
bounds/config rejection, due/delay helpers, sidecar persistence,
recent-skip/stale-fetch, corrupt/future/symlink sidecar refusal and
304/retry preservation). Both are registered in `tests/CMakeLists.txt`;
`test-addressbook-actions` and the `test-addressbook-idn` enum were
updated for valid Punycode payloads. The subscription follow-up keeps
fetched timestamps in memory for timer scheduling (no event-loop disk
I/O), distinguishes due-now/forced from unresolved or unpersisted
timestamps with configured backoff rather than a one-second loop,
applies earliest-due/forced scheduling after every successful download
including bootstrap, and catches future exceptions to reset/re-arm the
retry timer with non-secret diagnostics. Status: Implemented / static;
Pending CI compilation; Pending CI tests. No compiler, CTest,
sanitizer, live subscription, Java peer or workflow was run.

## December 24 Streaming admission and IRC parity continuation (PROP-2022, PROP-2039, PROP-2043, static)

Read-only comparison with Java 2.14.1 `ConnectionManager.java`,
`I2PTunnelIRCServer.java`, `I2PTunnelIRCClient.java` and `IRCFilter.java`
corrected the native Streaming admission and IRC tunnel paths:

- Streaming concurrent admission now counts active `New`/`Open` streams
  (closing, closed, reset and terminated release the slot) with the Java
  `>= max` threshold, fixing the old `> max` max+1 admission. Inbound SYNs
  count active streams in `m_IncomingStreams`; outbound
  `CreateNewOutgoingStream` shares the same cap and returns `nullptr`
  when saturated, matching Java's shared connection manager limit.
- `limitAction` carries the rejection reason's retry interval: Java 429
  Denied full HTML with `Retry-After` from the concurrent cap (120 s) or
  minute/hour/day throttle (60/3600/86400 s), omitted when zero, plus an
  explicit local `http503` full response. Custom responses decode only
  `\r`/`\n` escapes, reject raw controls and non-HTTP/missing-terminator
  input, are bounded to 1024 bytes and never interpolate peer data.
  Ports 443 use the Java reset path; `DROP_OVER_LIMIT` drops after three
  per-peer over-limit replies while retaining the per-listener 8/min and
  two-per-peer signing budget. Prepared tests cover exact headers/body,
  retry values, custom validation, 443 reset, over-limit drop and budget.
- IRC server registration uses a persistent bounded line buffer instead
  of per-write string streams: complete CRLF lines only, 1024-byte line,
  10-line and 30-second absolute limits, bad HTTP/BitTorrent/Gnutella
  first-line rejection, asynchronous IRC 499 error replies before close
  and USER hostname-only rewriting. Options support
  `ircserver.method=user|webirc`, `cloakKey` (random per tunnel if unset
  or SHA-256 of the trimmed passphrase), `fakeHostname` `%f`/`%c`,
  `webircSpoofIP` and `webircPassword`; secrets are validated, cleansed
  and never logged. `ClientContext.cpp` parses and forwards the new
  section options into `IRCServerOptions` (fail-closed with fixed
  non-secret errors) while preserving legacy `webircpassword`
  compatibility.
- IRC client filter now accepts bounded IRCv3 tags, `PASS`,
  `AUTHENTICATE`, `CAP` and the Java 2.14.1 allowed command sets,
  preserves USER username/mode/realname while replacing only a nonnumeric
  hostname, rewrites PING/PONG with a shared expected token, hides
  PART/QUIT reasons, allows only CTCP `ACTION` and drops all DCC/XDCC and
  other CTCP. Rate/line bounds remain and credential lines are never
  logged. Prepared tests cover tags, SASL/PASS/CAP, fragmented USER and
  CRLF, PONG, DCC rejection, registration parser limits/timeout/bad
  protocol, webirc/user option validation, deterministic cloak vectors
  and async registration error replies.

Status: Implemented / static; Pending CI compilation; Pending CI tests.
No compiler, CTest, sanitizer, live IRC/Java peer or workflow was run.
The IRC section options are wired, `docs/user-guide/tunnels.md` and
`docs/tutorials/irc.md` describe the response/IRC option behavior, and
the parity TSV rows are refreshed from the static register.

## December 24 direct datagram 61 KiB ceiling (PROP-2041, static)

Java `Datagram2.java:69,138-139`, `Datagram3.java:56,103-104` and
`I2PDatagramMaker.java:35,125-126` cap a complete encoded direct
datagram at `61 * 1024` bytes. `Datagram.h` now exposes that independent
`DATAGRAM_MAX_WIRE_SIZE` and keeps `MAX_DATAGRAM_SIZE` as its direct
payload/receive alias. `DatagramPayloadLimit` accounts for the exact
per-framing bytes before returning the payload capacity: Datagram1
identity plus signature; Datagram2 identity, two flag bytes, the
length-prefixed options block, optional offline section and signature;
Datagram3 sender hash, flags and options. Send paths reject payloads
above the exact framing limit, receive inflation is bounded to the same
61 KiB on a heap-allocated buffer (no 61 KiB stack frame), and the
DataMessage envelope static assertions prove both the 23-byte stored
gzip form and the zlib worst-case compressed envelope fit
`I2NP_MAX_MESSAGE_SIZE` (62708). `SAM.h` keeps its separate
`SAM_DATAGRAM_SEND_MAX_SIZE` (31744) and `SAM_RAW_SEND_MAX_SIZE`
(32768) limits unchanged; SAM receive posting uses the direct queue
bound and its UDP byte-accounting test stays on the SAM RAW cap.
Decompression bombs and frames above 61 KiB are still rejected without
delivery, and the fixed datagram send-queue count and Stop clearing are
unchanged for large payloads.

Prepared regressions extend `test-datagram-version-dispatch` (33 KiB
and exact-limit Datagram1/2/3 frames, exact limit+1 rejection, encoded
I2NP length bound, large-message queue accounting), `test-datagram-dispatch`
(33 KiB and exact-limit Datagram2/3 round trips, oversized receive
rejection, inflate-at-limit and decompression bomb), and
`test-sam-datagram-framing` (unchanged SAM constants). No new test file
or CMake registration was added. Status: Implemented / static; Pending
CI compilation; Pending CI tests. No compiler, CTest, sanitizer,
Java peer or workflow run was performed. Maximum-size payloads wrapped
through legacy ElGamal/AES or ratchet envelopes with optional
LeaseSet/ACK/NextKey blocks retain their separate garlic-size limits;
that encryption-layer boundary is outside this datagram framing change.

## December 24 router/netDb/transport parity continuation (PROP-2029..PROP-2033, static)

Read-only comparison with Java 2.14.1 `StoreJob.shouldStoreTo`,
`shouldStoreEncLS2To`, `FloodfillNetworkDatabaseFacade.shouldFloodTo`,
`IterativeSearchJob`, `ClientPeerSelector`/`TunnelPeerSelector`,
`NTCPTransport.expireTimedOut`, `EventPumper`, `InboundMessageState` and
`HandleFloodfillDatabaseStoreMessageJob` closes five P1 gaps by static
implementation:

- `NetDb.hpp` exposes the shared `IsUsableStoreTarget(RouterInfo,
  StoreTargetKind)` predicate with `RouterInfo`, `LeaseSet2` and
  `EncryptedLeaseSet2` (encrypted/RedDSA) kinds. It requires version
  `>= 0.9.62`, rejects DSA signing keys and accepts the Java
  `LeaseSetKeys.SET_BOTH` crypto types (ElGamal and ECIES-X25519 because
  `USE_ECIES_FF` is true). `SelectFloodfill`/`GetClosestFloodfill`
  (called by `Flood` and `NetDbRequests::SendNextRequest`/exploration)
  apply it with the payload kind. `GetClosestFloodfills` takes an
  optional target kind so store/lookup callers can filter while the DLM
  search-reply neighbor list explicitly keeps its unfiltered selection.
  `Destination.cpp` publication/lookup call sites pass
  `EncryptedLeaseSet2` or `LeaseSet2` explicitly for blinded/encrypted
  and standard LeaseSet requests.
- `TunnelPool` sizes a shared path validator in `TunnelConfig` hop order:
  outbound walks from the local RouterInfo through each hop, while
  inbound walks the reversed config order from the local end outward so
  each current hop is checked against its actual adjacent previous hop.
  `ValidatePeers` (inbound/outbound reuse) and `SelectExplicitPeers` use
  it with `IsRouterUsableForTunnel` and `TunnelPathDiversity`. The
  trusted/restricted first hop and connected-peer fast path now pass
  through the same predicate with the correct first-hop role and
  diversity instead of local shortcuts; `GetRestrictedPeer` and trusted
  family selection are only candidate sources.
- NTCP2 replaces the first-64-byte-only timer with a session-level
  establishment deadline armed in both `ServerLogin` and `ClientLogin`
  and covering all handshake transfers. Weak ownership plus an atomic
  generation reject stale callbacks; `Established`, `Terminate` and
  `Close` retire it. A deadline expiry closes silently (no termination
  frame before keys), and successful handshake transfers refresh the
  session activity timestamp without extending the total deadline.
- SSU2 incomplete reassembly uses an immutable
  `firstFragmentInsertTime` set only on entry creation (initialized for
  pooled acquires), never refreshed by later fragments. `IsExpired` uses
  the Java 10-second `now > receiveBegin + 10` rule in cleanup and
  before accepting an arriving first/follow-on fragment, removing
  expired state; existing duplicate, last-fragment and fragment/byte
  bounds remain unchanged. The unreachable RouterContext-mutating
  PeerTest branches in base `SSU2Session::HandleAddress` are removed
  (base sessions keep validation and `SessionCreated` Address receipt;
  the corroborated observation remains owned by
  `SSU2PeerTestSession::HandleAddress`/`ApplyOurEndpoint`, preserving
  the `b8284afba` effective path), and PeerTest msg 4's introducer
  reschedule uses the already computed null-safe `v4` family instead of
  dereferencing `m_Address`.
- DatabaseStore RouterInfo admission classifies sources explicitly with
  `RouterInfoStoreSource` (`UnsolicitedPublication`, matched
  `LookupReply`, `Update`, `Reseed`, plus `Ordinary` internal callers).
  A thread-safe pending-lookup key index in `NetDbRequests` identifies
  matched replies. Tokenless direct and tunnel-origin stores are now
  unsolicited publications; wire reply-token presence and origin no
  longer decide adaptive pdrop eligibility, while updates, matched
  lookup replies and reseed keep bypassing the probability check.

Prepared regressions extend `test-netdb-router-admission` (store-target
predicate and selector filtering, unfiltered DLM neighbor selection,
source classification/update/reseed resolution and pending lookup index),
`test-tunnelpool-reuse-policy` (trusted/restricted first-hop rejection,
explicit and inbound/outbound config-order adjacency validation),
`test-ntcp2-handshake-bounds` plus the compile-free
`check-ntcp2-initial-deadline.cmake` contract (total deadline arming,
generation/weak cancellation and lifetime), and
`test-ssu2-fragment-ordering` (immutable receive start, expiry before
fragment acceptance, pooled defaults and cleanup expiry). The compile-free
`check-control-security.cmake` lane also pins the base/PeerTest Address
ownership split and null-safe PeerTest msg 4 family reschedule. No new
test file or CMake registration was needed. `docs/user-guide/configuration.md` records that
`netdb.adaptiveadmission` covers tokenless direct and tunnel-origin
unsolicited publications, while matched lookup replies, updates and
reseed bypass. Status: Implemented / static; Pending
CI compilation; Pending CI tests. No compiler, CTest, sanitizer,
Java peer or workflow run was performed.

## December 24 ratchet ACK transaction and tag cleanup (static)

The ECIES-X25519 ratchet send path now stages ACK-block consumption,
LeaseSet expiry/submission transitions, ACK-request message ID and
attempt counters, and the local send/request timestamps in
`PreparedPayload`. `CreatePayload` no longer mutates live session state;
`WrapSingleMessage` commits only after `WrapPayload` returns a complete
I2NP packet. Failed or throwing allocation/encryption paths therefore
preserve pending ACK obligations and timestamp state, while a successful
retry consumes each staged ACK once. `WrapMultipleMessages` keeps its
first packet transactional and its clove-only batches cannot duplicate or
consume ACKs. The ACK-request expiry now uses the dedicated bounded
`ECIESX25519_INBOUND_ACK_OBLIGATION_TIMEOUT` (600 seconds) instead of
the outbound `m_AckRequestInterval`, and inbound ACK obligations,
send-activity and ACK-request scheduling use monotonic milliseconds so
NTP wall-clock jumps cannot discard or retain state. Session wall-clock
timestamps and wire DateTime fields keep their existing epoch semantics.

Destination tag cleanup no longer reads mutable tagset fields outside the
session state lock: receive-tagset expiry and trim-behind metadata are
atomic, the intermediate symmetric-key cache uses a per-tagset leaf mutex
with the documented lock order (`m_StateMutex` -> `m_TagsMutex` ->
tagset leaf lock), and removed tagsets are still destroyed outside
`m_TagsMutex` so New Session Reply destructor callbacks cannot deadlock.
The optional tag-map bucket shrink catches `std::bad_alloc` without
letting an allocation failure escape cleanup.

Prepared regressions extend `test-eciesx25519-ratchet-session` with
dedicated inbound ACK timeout/boundary tests independent of short and
long outbound intervals, failed-single/multi/new-session wrap state
preservation and retry-once ACK commit checks, tag cleanup key pruning,
New Session Reply tagset destructor ownership, and concurrent tagset
cleanup/session-mutation stress. No new test file or CMake registration
was needed. `LeaseSetDestination::HandleCleanupTimer` and
`RouterContext::HandleCleanupTimer` now catch cleanup exceptions and
always rearm their timers with fixed non-secret diagnostics.
Status: Implemented / static; Pending CI compilation; Pending CI tests.
No compiler, CTest, sanitizer, Java peer or workflow run was performed.

## December 24 static audit follow-up (PROP-2045, static)

A read-only memory/concurrency audit of the candidate worktree added
fail-closed and lifetime corrections without dynamic validation:
`ComputeNTPOffsetMilliseconds` returns `std::optional` so invalid
receive/transmit timestamps cannot masquerade as a zero correction, and
NTP receive/transmit ordering compares rollover-aware seconds. I2PControl
share queries read the live atomic `RouterContext::GetShareRatio`,
NetworkSetting requests stage all operands before applying (rollback on
share enqueue failure), share dispatch is nonblocking and treats
`Accepted` as accepted, and supervised restart reserves/dispatches the
authoritative policy generation before replying. Destination auth-key
parsing rejects malformed, gapped, out-of-range or non-contiguous option
sets instead of silently dropping entries; I2CP plain hash lookups no
longer auto-blind, non-strict initial auth allows DestLookup/
GetBandwidthLimits, and SAM SEND uses per-command unspecified 0/raw-18
defaults rather than session defaults. Ratchet ACK obligations and
timestamps commit only after complete wrapping, inbound ACK obligations
use a monotonic 600-second timeout, and tag cleanup uses leaf locking
plus exception-safe shrinking; cleanup timers rearm after caught
exceptions. SSU2 removes unreachable base PeerTest branches and uses
null-safe msg 4 family selection. Worker credentials reject uid 0 and
gid 0, return value snapshots, SELinux `openi2pd_t` receives only the
documented `setuid`/`setgid`/`setpcap` and boolean-scoped
`net_bind_service` capabilities, and unreadable confined contexts fail
closed. Torrent tracker tiers preserve `-1` and read under one registry
lock. Prepared regressions extend `test-ntp-timesync-lifecycle`,
`test-privsep-credentials`, `test-i2pcontrol-parity`,
`test-eciesx25519-ratchet-session`, `test-sam-control-framing` and
`test-clientcontext-registry`; `check-control-security.cmake` and
`check-selinux-policy.cmake` pin the contracts. Status: Implemented /
static; Pending CI compilation; Pending CI tests. No compiler, CTest,
sanitizer, Java peer or workflow run was performed.

## December 24 interoperability harness and parity alignment (PROP-2046..PROP-2057, static)

Reference and version alignment: Java 2.14.1 publishes I2P API/netdb
version `0.9.71` (`CoreVersion.PUBLISHED_VERSION`). `libi2pd/version.h`
now advertises `0.9.71` on network ID 2 while product version 4.1.0 and
all historical 4.1.0 artifacts remain unchanged (`PROP-2001`). All items
below are Implemented / static, Pending CI compilation and Pending CI
tests; none is dynamically validated on the current worktree.

Interoperability harnesses:

- `tests/interop/vector-peer.cpp` (`interop-vector-peer`, CTest
  `interop-vectors`) links the production I2NP, I2CP and SAM parsers,
  handles the checked-in vector corpus without a Java runtime, and runs
  via `check-vectors.pl --binary` (both `interop-vectors` and
  `interop-reference-vectors`). The runner enforces a 30-second per-case
  alarm, output cap and exact JSON/exit verdicts; accepted I2NP cases may
  declare `checksum_valid:false` to require an intentional mismatch.
- `identity-peer` now has `--verify` for Java-generated destinations and
  the Java harness signs and sends length-prefixed `wire || signature`
  frames for Ed25519, P-256, P-384, P-521 and RSA-2048; native parsing
  requires canonical identity re-serialization, exact signature extent,
  valid signature, and rejects altered signature and destination bytes.
  `IdentityEx`/`PrivateKeys` default RSA verification is Java's
  DigestInfo mode; `RawDigest` is explicit for SU3/hash-operand callers
  (`PROP-2046`). The build-linux interop job additionally requires
  exactly the named CTest verdicts through `check-ctest-verdicts.pl`.
- `build-linux.yml` gains an opt-in `java_mixed_interop` job/matrix
  (OpenSSL 3.x/4.x) that builds the pinned Java 2.14.1 router and native
  i2pd, then runs `mixed-router-exchange.sh` on loopback private network
  ID 42. `MixedRouterExchange.java` writes a readiness marker only after
  real router.info/router.keys/I2CP listener creation, seeds each signed
  RouterInfo into the other canonical netDb shard, and verifies exact
  bidirectional I2CP datagram payloads. Services, reseed, proxies and
  public-network access are disabled; no credentials are read. The job
  is gated in `check-workflows.pl` and has not been executed
  (`PROP-2047`).

Wire and behavior alignment:

- SOCKS5 RESOLVE returns the fixed Java `BND.PORT=1`
  (`SOCKS5_RESOLVE_REPLY_PORT`) instead of echoing the requested service
  port (`PROP-2048`).
- Server-tunnel options match Java `I2PTunnelHTTPServer`: `rejectUserAgents`
  is a boolean enabling `userAgentRejectList` (legacy native list value
  still accepted), `none` rejects a missing User-Agent, and POST throttling
  is disabled unless `maxPosts`/`maxTotalPosts`/legacy `postMax` is
  configured, with 300-second window, 1200-second peer hold and
  600-second total hold defaults (`PROP-2049`).
- I2PControl `knownpeers` excludes the local router; router network status
  maps native statuses and hidden/inbound-TCP/floodfill/fast capability to
  Java `NETWORK_STATUS` ordinals 0..14 for both IPv4 and IPv6 fields
  (`PROP-2050`). Hashed password persistence was closed statically by
  `PROP-2018` in the 2026-12-25 continuation (native PBKDF2 artifact, not
  Java bcrypt).
- Address-book subscription parsing treats a leading `;` as a full-line
  comment and strips `#` from any position, including trailing comments;
  HTTPS sources are retained but fail closed instead of downgrading to
  cleartext HTTP (`PROP-2051`). Verified TLS fetching and bounded
  I2P-only redirects were closed statically by `PROP-2040` in the
  2026-12-25 continuation (no CRLs; Java 2.14.1 itself does not perform
  verified `.i2p` HTTPS).
- I2CP HostLookup completion is bounded by Java's timeout (15 s default,
  minus 500 ms when above 1.5 s), cancels the pending timer on completion,
  sends option-specific `LeaseSetLookupFailure` only for option requests,
  and suppresses stale late replies (`PROP-2052`).
- Garlic clove flag `0x10` consumes the four-byte delay instruction after
  mode-specific fields in both decrypt and encrypt paths; tunnel-endpoint
  initial fragments honor flag `0x04` extended options (one-byte length,
  opaque option bytes before fragment size) with truncated-header drop
  (`PROP-2053`).
- Reseed trust loading follows Java's directory split: certificates from
  `certificates/reseed`, revocations from `certificates/revocations`, and
  legacy CRLs under `certificates/reseed` remain accepted; both manifests
  are hashed completely and compared before publishing parsed trust state
  (`PROP-2054`).
- I2NP/NTCP2/SSU2 compact dates round to the nearest second
  (`(expiration + 500) / 1000`, clamped) and reconstruct at the
  half-second offset `seconds * 1000 + 500` (`PROP-2055`).
- I2PSnark extension handshake omits `metadata_size` for magnet/no-info
  state while advertising `ut_metadata`, adds `p` (listening port) and
  `upload_only=1` for partial seeds; incoming `metadata_size` of 0,
  negative or above 8 MiB clears the remote size. Private torrents
  announce only the primary `announce` URL and ignore `announce-list`;
  announce parameters append to an existing tracker query string; initial
  discovery sends `event=started`. HTTP tracker connections default to
  port 80 and include an explicit URL port in `Host` without rewriting
  the stored URL; UDP connect/announce dispatch failure returns false and
  enters the failure ladder. Peer inactivity uses 240 s for an unwanted
  remote seed and 480 s otherwise with both send and receive activity;
  legacy BEP 5 PORT message type 9 requires an established authenticated
  non-private peer with DHT support, a 1..65534 port and the shared DHT
  hint throttle. Android minimal-magnet validation accepts only optional
  `dn` and matching `xl` in addition to the v1 hash and avoids duplicating
  `xl` in previews (`PROP-2056`, `PROP-2057`).

Stale tracking corrections: `Signer::Sign` is already `bool` with
`Signer::SignVerified`, and `LocalLeaseSet2`/`LocalEncryptedLeaseSet2`
self-verify before publication (`CRY-236` closed statically). Client-side
MetaLeaseSet resolution (`I2P-016`) is not a Java 2.14.1 gap: Java client
send paths reject MetaLeaseSet with `STATUS_SEND_FAILURE_META_LEASESET` and
do not follow Meta entries; native I2CP reports the `MetaLeaseSet` status
instead. `FEAT-0001` reflects wire `0.9.71`.

Residuals recorded at the time of this December 24 batch were
subsequently closed statically by `PROP-2018`, `PROP-2025`, `PROP-2034`,
`PROP-2040`, `PROP-2058`..`PROP-2068` and `CRY-237` in the December 25
static completion continuation below. Remaining residuals are tracked in
that section: Sybil analysis, client-side negative/blind cache and
LeaseSet receipt separation, SusiMail capabilities, I2PSnark durable
magnets/BEP 12/endgame/layered bandwidth and live peer exchange,
`NET-172`/`SEC-025` transport residuals, Android device/UI/SAF and
package/AppArmor/SELinux enforcing runtime evidence, and global
network/router/verifier privilege separation. Prepared regressions for
this batch were `interop-vectors`, `interop-reference-vectors`,
`interop-identity`, `interop-reference`, `interop-hybrid`, the three SU3
vectors, and updated `test-routerinfo-rsa-reject`, `test-socks-resolve`,
`test-i2ptunnel-targets`, `test-i2pcontrol-parity`,
`test-i2cp-session-lifecycle`, `test-garlic-clove-policy`,
`test-tunnel-endpoint-fragments`, `test-su3-bounds`,
`test-i2np-dispatch-policy`, `test-torrents-verify-parity`,
`test-torrents-scheduler`, `test-torrents-pex`,
`test-torrents-tracker-dispatch`, `test-torrents-admission` and Android
`TorrentControlTest`. No compiler, CTest, sanitizer, Gradle, Java peer,
mixed router, package or workflow run was performed for this batch.

## December 25 static completion continuation (PROP-2018, 2025, 2034, 2040, 2058..2068, CRY-237, static)

Reference: stable comparison target remains Java `i2p-2.14.1`
(`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`). Java master `c594169` was
reviewed read-only as future/experimental context only (including future
reseed anchors/default source), not as the target. Upstream
`PurpleI2P/i2pd:openssl` range `af5ec421..711b026c` was reviewed with
`528eb669` already implemented locally; remaining dispositions are in
[docs/upstream-sync.md](../upstream-sync.md). No source import, merge,
cherry-pick or dynamic comparison is claimed. All changes below are
Implemented / static, Pending CI compilation and Pending CI tests; no
current-worktree compiler, CTest, sanitizer, Gradle/device, Java peer,
mixed-router, package or workflow run exists.

Completed static slices:

- **I2PControl credential persistence (`PROP-2018`).** Native
  `openi2pd-i2pcontrol-v1` PBKDF2-HMAC-SHA256 artifact at private leaf
  `i2pcontrol.passwd` (fresh CSPRNG 16-byte salt, 32-byte key, 100k..2M
  iterations, canonical lowercase LF record) with constant-time verify,
  legacy `i2pcontrol.password` migration only while the artifact is
  absent, token invalidation on change, Java-compatible `SettingsSaved`
  boolean, default-password loopback/peer rules and fail-closed locked
  state after ambiguous replacement. Delegated artifact kind 14/private
  input class 21 with ENOENT-only `I2P0` absence marker and stored-marker
  spoof rejection. Not byte-compatible with Java `I2PControl.conf`
  bcrypt (`$2a$10$`). Prepared tests: `test-i2pcontrol-credential`,
  `test-i2pcontrol-parity`, data-storage/artifact tests and
  `check-control-security.cmake` pins.
- **Address-book verified HTTPS and redirects (`PROP-2040`).**
  Subscription fetch uses TLS 1.2 minimum, mandatory `verify_peer`,
  required system trust paths plus optional bounded operator anchors
  under `certificates/ssl` (regular non-symlinks with valid windows,
  64 files/256 entries/256 KiB per file/1 MiB total), SNI and hostname
  checks, 512-byte URL ceiling, at most five I2P-only redirects without
  HTTPS-to-HTTP downgrade, and original-source metadata/ETag/retry
  identity. CRLs are not processed; Java 2.14.1 itself does not perform
  verified `.i2p` HTTPS, so the local policy is stricter. Prepared tests:
  `test-addressbook-subscription-tls`,
  `test-addressbook-subscription-redirects`,
  `test-addressbook-subscription-cadence`.
- **I2CP delivery status/reliability (`PROP-2034`).** Full Java
  MessageStatus table 0..23 including `BadOptions` 12, `Overflow` 13,
  `LocalLeaseSet` 15, `UnsupportedEncryption` 17, `BadLeaseSet` 19,
  `ExpiredLeaseSet` 20 and `Loopback` 23; `Accepted` is nonterminal and
  every terminal code settles a token once; `i2cp.messageReliability=none`
  suppresses every outbound status while delivery proceeds; bounded 256
  pending deliveries per destination use CSPRNG tokens and
  `(generation, nonce)` fencing; ElGamal DeliveryStatus and
  ECIES/ratchet ACK tokens correlate; local/loopback/local-failure and
  remote LeaseSet classification statuses are emitted; publication tokens
  are never consumed as delivery ACKs. Prepared tests:
  `test-i2cp-delivery-status`, `test-i2cp-blinding-info`,
  `test-eciesx25519-ratchet-session`.
- **Typed live configuration preview/apply (`PROP-2025`).** `CONFIG`
  remap shows compiled `live`/`restart-required` action per allowlisted
  option; `CONFIG-PREVIEW <key> <value>` validates the typed descriptor
  and issues a 30-second single-use 32-hex CSPRNG ticket (max 32 stored);
  `ADMIN CONFIG-APPLY <ticket>` consumes it once and enforces queue
  generation, live revision, live option, normalized proposal and
  unchanged observed value; live delegation maps only to existing typed
  bandwidth/share/notransit/loglevel handlers and unchanged values return
  `noop`. No generic writer, file mutation or process option-map write.
  Prepared tests: `test-tui-live-config`, `test-tui-protocol`.
- **`SecureBytes` capacity cleansing (`CRY-237`).** Owning byte container
  cleanses the complete allocated capacity on destruction, clear,
  assignment, resize/shrink, reallocation and move (including
  allocation-failure paths); capacity beyond size is zero, copies
  allocate independent storage, moves copy into fresh storage and cleanse
  the source, strong exception guarantee and 16 MiB cap, no implicit
  vector/string conversion; `swap` exchanges ownership without cleanse.
  It now owns `PrivateKeys` signing/offline keys, `B33OfflineKeys`,
  `LocalEncryptionKey` private scalars, `Destination::m_LeaseSetSecret`
  and streaming blinding auth secrets. Residual caveats: compatibility
  `std::vector`/`std::string` secret holders and parameters remain (for
  example `I2CPBlindingInfo::signingKey`/`authPrivateKey`/`secret`,
  `ParseLeaseSetSecretOption` string overload, tools/common secret
  string/vector paths and configuration/auth strings) without a
  full-capacity guarantee; convert or keep bounded. Prepared tests:
  `test-secure-bytes`, `test-i2cp-blinding-info`.
- **I2PSnark tracker deadlines and retransmission (`PROP-2058`).** HTTP
  tracker uses 45 s connect/header timeout then 60 s body-inactivity
  reset per chunk (fast stopped announce 5 s connect, 60 s body) with an
  8 KiB read buffer and parser tail; monotonic regression grants one
  full budget. BEP 15 uses 15 s default transaction timeout doubling per
  failure to 120 s, 60 s total announce budget with 45 s connect
  reserve, 5 s fast stopped budget, max 3 resends, stable serialized
  payload/transaction ID, generation-fenced replies and per-tracker
  failure count; dispatch failure returns false and enters the ladder.
- **BEP 9 peer metadata ceiling (`PROP-2059`).** `MAX_PEER_METADATA_SIZE`
  is Java's `MAX_NUM_TORRENT_PIECES * 20 * 5 / 4 = 1,638,400` bytes for
  handshake advertisement, incoming `metadata_size` and peer metadata
  assembly, while local metainfo parse/import/creation/HTTP fetch and
  persistence retain the 8 MiB `MAX_TORRENT_METADATA_SIZE`; static
  assertions pin both.
- **Android creation UI (`PROP-2060`).** Private-root
  `TORRENT-CREATE-V1` supports safe basename source, auto or power-of-two
  16 KiB..64 MiB piece size, public/private, flat one-tier or contiguous
  `tier:URL` rows from 0 (no mixing/empty/gaps), max 100 records/2048-byte
  token/4096-byte request line, private requires trackers, catalog
  selection, and a distinct `TORRENT-CREATE-CANCEL` action; bounded
  `Creation` snapshot parsing clamps counters and recognizes cancelled
  messages; en/es/ru/zh-CN strings updated. Native engine commands already
  existed.
- **HTTP server-tunnel keep-alive/pipelining (`PROP-2061`).**
  `I2PHTTPServerSession` validates each request/response and applies
  policy/header rewrites per request; coalesced/pipelined bytes stay in a
  bounded 16 KiB buffer and are parsed as the next request, never
  raw-forwarded; fresh backend per request with forced `Connection: close`
  except accepted upgrade; strict Content-Length/chunked/close-delimited
  and bodyless status handling, chunked trailer validation; phase
  timeouts 15 s first header, 130 s keep-alive header, 60 s response
  header, 300 s I/O idle; 100-request cap; `Connection: close` insertion.
- **Streaming destination access/`limitAction` (`PROP-2062`).**
  Per-destination/session `i2cp.enableAccessList`,
  `i2cp.enableBlackList`, `i2cp.accessList` and
  `i2p.streaming.limitAction` plus immutable router-wide startup
  `i2p.streaming.blacklist`; bounded Java peer tokens (64 KiB/4096
  entries/1024-byte tokens; base64/base32 hashes, destinations,
  `.b32.i2p`, local-only `.i2p` names); both flags reproduce Java
  blacklist/empty-access deny-all; oversized input fails closed.
  Access/blacklist denials run before counters and are always silent;
  filter/throttle/concurrency/backlog Follow effective limitAction
  (reset/drop/http/http503/bounded custom), port 443 forces reset except
  explicit drop, per-port overrides and reconfigure propagation; echo/ping
  dispatch enforces policy; proxy/shared-destination options wired.
- **Ratchet inbound NEXT_KEY guard (`PROP-2063`).** Only current inbound
  ES tagset may be ratcheted; a pending next key blocks a second; at
  least 128 consumed tags required on current set; pending pointer
  published before tag generation, promoted only on first authenticated
  tag; superseded set expires after 30 s via monotonic shortening that
  never extends a deadline; weak references avoid ownership cycles;
  termination/expiry/cleanup release both inbound sets; existing
  eight-split/180 s pending NSR reply-tagset bound retained.
- **Delegated router-storage reads and signer reap (`PROP-2064`).** IPC
  protocol 7 adds `RouterStorageReadRequest` (46, router-storage endpoint,
  9-byte ceiling) and `RouterStorageReadReply` (47, core endpoint,
  14+32768-byte ceiling), descriptor-free, request
  `generation(u32)|file(1..4)|limit(0..32768)` and reply with
  status/file/generation/complete length/data length/data; non-OK carries
  no data. Unix worker validates fixed leaves as regular single-link
  worker-owned files without following links, scrubs on failure; client
  scrubs output on every failure/absence, retires unrelated/malformed/
  refused channels and never replays. Daemon installs reader before init,
  requires reader for delegated storage/signer and Linux forwarded signer
  runs, revokes reader before stopping worker and on failed init.
  `RouterSigner` retirement closes channel, bounded 500 ms stop, falls
  back to `Disown()` on error, cleanses partial signatures; `WorkerPid`
  is diagnostic only. Versions 1..6 remain decodable per type; Windows
  keeps supervisor fixed-file read path.
- **Torrent initialization split (`PROP-2065`).** `BuildTorrentInitPlan`
  runs on the disk worker as read-only observation (except POSIX two-link
  recovery owned by storage) without mutating live `Torrent`/
  `TorrentFile`/`Piece`; `CommitTorrentInitPlan` runs on the service
  thread, checks generation and exact live instance, installs resume
  persistence/payload/scratch, applies planned path/part/root state and
  document cleanup, and clears the capacity gate once; test checkpoints
  `ResumeInstalled`/`FilesApplied`/`ScratchInstalled` witness ordering and
  stale-instance rejection.
- **Reseed trust anchors/default sources (`PROP-2066`).** Added
  `operator_at_tidepeers.org.crt` (serial
  `4C6BCE5AD82673D643B1BE271FC1BAD1`), renewed
  `creativecowpat_at_mail.i2p.crt` (serial `2324573B7F2FDF93A6`),
  prepended `https://reseed.tidepeers.org/` to default `reseed.urls`
  and added the OpenBSD PLIST entry; `test-su3-bounds` pins serial/CN.
  Aligned to reviewed Java master `c594169`; stable target remains
  2.14.1.
- **Upstream review (`PROP-2067`).** Read-only `openssl`
  `af5ec421..711b026c` review recorded in
  [docs/upstream-sync.md](../upstream-sync.md); `528eb669` already
  implemented locally, remaining commits merge-only/equivalent/
  inapplicable; no import claimed.
- **Transport/tunnel alignment (`PROP-2068`).** TunnelPool constructor
  clamps configured quantities to 1..16 while `Reconfigure` rejects
  non-positive counts without mutating the existing pool; NTCP2 pending
  admission keys `0200::/7` Yggdrasil IPv6 peers by full `/128` while
  ordinary IPv6 remains `/64` and mapped IPv4 shares `/32`; SSU2
  failed-endpoint substitution uses the non-creating `GetProfileIfExists`
  snapshot.

Prepared regressions: new `test-i2pcontrol-credential`,
`test-addressbook-subscription-tls`,
`test-addressbook-subscription-redirects`,
`test-i2ptunnel-server-http`, `test-secure-bytes`,
`test-tui-live-config`, `test-i2cp-delivery-status`; extended
`test-i2pcontrol-parity`, `test-i2ptunnel-http`,
`test-addressbook-subscription-cadence`,
`test-streaming-limitaction`, `test-eciesx25519-ratchet-session`,
`test-ratchet-tag-publication`, `test-privsep-protocol`,
`test-datastorage-client`, `test-datastorage-worker`,
`test-datastorage-protocol`, `test-router-storage`,
`test-artifact-storage`, `test-routercontext-update-race`,
`test-torrents-admission`, `test-torrents-security`,
`test-torrents-engine-interop`, `test-torrents-verify-parity`,
`test-torrent-bencode`, `test-tui-protocol`, `test-su3-bounds`,
`test-tunnelpool-build-backoff`, `test-ntcp2-handshake-bounds`,
`test-router-profile-race`, `test-i2cp-blinding-info`,
`test-i2cp-session-lifecycle` and Android `TorrentControlTest`.
`tests/check-control-security.cmake` pins the new credential, artifact,
protocol v7, ratchet, SecureBytes, streaming, HTTP keep-alive,
subscription TLS/redirect, tracker deadline, BEP 9, torrent init split
and live-config contracts; `tests/check-ci-runtime-contracts.cmake` is
included by that checker and had no separate change in this worktree
batch.

Remaining residuals kept explicit: `PROP-2002` Sybil analysis;
`PROP-2005` reverse blind-data cache, `PROP-2006` LeaseSet receipt/client
sub-DB separation and `PROP-2007` client destination negative cache;
`PROP-2010`/`PROP-2023` SusiMail capabilities; `PROP-2015` creation
metadata options; `PROP-2016` deferred rekey actions; `PROP-2019`
service lifecycle; `PROP-2024` address-book conflict view; `PROP-2026`
native Identicon/RandomArt; deliberate non-goal/policy decisions
`PROP-2011` self-update, `PROP-2012` blockfile compatibility and
`PROP-2028` optional peer bonus/proxy header toggles; I2PSnark durable
magnets, BEP 12 tiers, endgame and layered bandwidth; `NET-172`/`SEC-025`
transport residuals; global privilege separation and core write-denying
policy; Android device/UI/SAF, SELinux/AppArmor enforcing, service and
package runtime evidence; and the full current-revision manual CI
matrix. No compiler, CTest, sanitizer, fuzzer, Gradle/device, Java peer,
mixed router, package or workflow run was performed for this worktree
batch.

## December 25b static bounded services, Sybil and client-cache continuation

All rows in this section are Implemented / partially implemented static,
Pending CI compilation and Pending CI tests; no current-worktree dynamic
validation is claimed.

- **Sybil analysis v1 (`PROP-2002`, PARTIAL).**
  `libi2pd/SybilAnalysis.{h,cpp}` is a pure deterministic Java 2.14.1
  formula implementation over immutable caller snapshots (IPv4 /32,/24,/16,
  IPv6 /64,/48, local network, top-20 floodfill pairs, top-10 routing-key
  proximity, family status matrix, caps/version, runtime ban) with hard
  bounds (4000 routers, 256 report rows, 16 reasons/160 bytes, checked pair
  budget). `RouterInfo` stores bounded version/family metadata in an
  immutable `AtomicSharedPtr` snapshot; `Families::ClassifyFamily` keeps
  trusted-anchor verification strict. `daemon/SybilAdapter.cpp` maps live
  NetDb/local context into the analyzer; `daemon/SybilService.cpp` owns a
  joinable worker, periodic scheduling (default 24 h, min 1 h, 15 s plus
  75-minute uptime delay), single-flight manual trigger and stop gate.
  `libi2pd/Config.cpp` registers `sybil.frequencyhours`,
  `sybil.threshold`, `sybil.analyzeall`, `sybil.enableblocking` (default
  false) and `sybil.blockhours`; opt-in timed hash-only bans are a separate
  512-entry memory-only Blocklist table consulted by runtime-ban checks and
  never write the operator blocklist or resolve hosts. Typed `SYBIL [limit]`,
  `ADMIN SYBIL-RUN [ALL]`, additive TUI overview and `y`/`Y` confirmation
  are wired. Residual: profile first-heard/failed-lookup points, persisted
  Java report/blocklist formats and automatic IP/hostname blocking; the
  Android bounded read/run UI and closed JNI actions are also implemented
  statically.
- **Destination negative cache (`PROP-2007`, IMPLEMENTED).**
  `DestinationNegativeCache` bounds transient failures by exact 32-byte
  lookup key (3 failures in a 2-minute window, 256 entries, deterministic
  oldest eviction, no read eviction) and permanent unsupported-crypto
  identities (128 canonical validated `IdentityEx` copies). `RequestLeaseSet`
  suppresses doomed lookups; only terminal failures after a sent query
  charge the transient table; success clears; Stop/Start clear. I2CP maps
  unsupported LeaseSet/bad-destination completion to status 17 and plain
  HostLookup/DestLookup can return the stored identity without authorizing
  a send or route. Reverse blind cache (`PROP-2005`) and receipt/client-DB
  separation (`PROP-2006`) remain open.
- **Runtime service lifecycle (`PROP-2019`, PARTIAL).** Closed
  `ADMIN SERVICE-SET <sam|bob|i2cp|i2pcontrol> ON|OFF` selection with exact
  lowercase ids/modes, idempotent outcomes and additive
  `runtime.service=<id>|<running>|<configured>` rows in the full `SERVICES`
  response. `ClientContext` constructs/starts candidates under its
  lifecycle lock and retains up to eight stopped generations for raw
  getter safety; Daemon guards I2PControl, starts configured control before
  admin/TUI exposure and catches start/stop failures without `ThrowFatal`;
  runtime toggles never write configuration. TUI Services `k` prompt sends the typed command; Android closed
  `runtime-services`/`service-set` JNI actions and confirmed start/stop UI
  are also wired. Dynamic lifecycle/device validation remains pending.
- **Deterministic renderers and presentation (`PROP-2026`,
  IMPLEMENTED).** Pure `libi2pd/Identicon.{h,cpp}` implements Java array
  hash, NineBlock Identicon descriptor/geometry/SVG (16..512, <=16 KiB)
  and GnuTLS/OpenSSH RandomArt ASCII/Unicode (17x9, <=4096 bytes) with no
  IO/network/log/RNG/clock/active HTML. Full MIT DocuVerse and OpenSSH/BSD
  notices are kept in the source and `NOTICE`; `docs/file-headers.md`
  documents the intentional third-party header exception. The daemon
  exposes read-only `IDENTITY-ART` and `IDENTITY-ICON` for `router` or
  live service ticket, with strict bounded canonical response parsers.
  TUI `i`/`p` shows fixed 11x19 no-wrap RandomArt with narrow/short
  fallback and trust wording; Android `showAddress` shows QR, selectable
  address, Canvas Identicon geometry and monospace RandomArt with
  unavailability states and four-catalog strings. No WebView/SVG
  execution or terminal Identicon approximation is used.
- **Regression corrections.** BEP 10 `SendExtendedMsg` keeps encoded `p`/
  `upload_only` strings alive until dictionary serialization; registered
  streaming test fixtures stop their context/owner to break the destination
  cycle; Windows credential absence accepts `ERROR_PATH_NOT_FOUND`; stale
  stopped/removed tracker timers retire without charging failure. Prior
  static batch remains Pending CI compilation/tests.

Prepared tests: new `test-sybil-analysis`,
`test-destination-negative-cache`, `test-identicon-render`,
`test-runtime-services`, extended `test-blocklist-enforce`,
`test-tui-protocol` and Android `RuntimeAdminPolicyTest`, plus
`tests/check-control-security.cmake` source pins. The full manual matrix
on the corrected revision remains pending.

## December 25d static interoperability, creation, Sybil, conflict and blind-cache continuation

All items in this section remain Implemented / partially implemented
static, Pending CI compilation and Pending CI tests; no current-worktree
dynamic validation exists. Historical 4.1.0 and earlier runs remain
historical evidence on their exact commits.

- **Upstream peer-rate decay (`PROP-2069`, IMPLEMENTED).** The reviewed
  `PurpleI2P/i2pd:openssl` window `711b026c..faa9106` adapts `e44dd08`
  to a 10-second linear decaying peer rate with actual received/sent
  block-length accounting, overflow-safe decay/sample helpers, monotonic
  timestamp guards and stale-direction reset. `UpdateIdleRates` and the
  old fixed sampling window were removed; `test-torrents-scheduler` pins
  the arithmetic. No upstream tree is imported and no dynamic comparison
  is claimed.
- **Torrent creation metadata and web seeds (`PROP-2015`,
  IMPLEMENTED).** Every native-created torrent records an automatic
  service-thread Unix-second `creation date`; imported dates and unknown
  extras round-trip canonically without duplicate keys. Optional comment
  (1024 UTF-8 bytes) and created-by (255) are validated before source
  hashing. `TORRENT-CREATE-V2` adds strict lowercase hex tokens with `-`
  absence while V1 stays compatible; `TORRENT-CREATE-V3` adds optional
  BEP 19 web seeds (up to 32 distinct 1..2048-byte I2P HTTP URLs, raw
  encoded `url-list` <=16 KiB, rejected for private torrents), validated
  before traversal/hashing/admission and emitted once as a byte-string
  list that survives rewrites. TUI advanced creation uses the full
  4096-byte prompt/request budget with localized V3 prompts; Android
  private-root creation sends V3 and SAF creation carries metadata plus
  optional seeds through the closed v1/v2 CREATE envelope to the extended
  `buildTorrentMetadata` JNI builder. Java `MetaInfo -w` rewrite/import
  web-seed editing and live Android/CI evidence remain outside this
  implementation.
- **LeaseSet receipts and local request fences (`PROP-2006`,
  PARTIAL).** Pending local LeaseSet authorization carries a generation
  token, absolute deadline, bounded ordered lease snapshot and consecutive
  failure count; late/repeated completions and timers cannot overwrite a
  successor. A five-failure ladder schedules bounded exponential rerequests
  (1..30 s), an installed fresh LeaseSet with unchanged tunnel IDs and
  gateways skips duplicate requests beyond a two-minute margin, and
  Java LS1/LS2 timestamp fudge is applied. `Start()` reopens the request
  gate. NetDb and destination caches now keep immutable receipt metadata
  outside shared LeaseSet objects: validation precedes duplicate receipt
  merging, lookups answer only current public published entries, reply-only
  entries survive cap trimming, decrypted encrypted-LS2 inner entries get
  all-false receipts, and the destination cache is capped at 750 with
  duplicate/older pending completion returning the cached object. Residual:
  the main NetDb has no pending LeaseSet request index yet, so all
  main-cache LeaseSet stores are classified as unsolicited publications;
  legacy type-21 selection and wire-response non-ID correlation remain
  open.
- **Sybil profile scoring, exact-address blocking and persistence codec
  (`PROP-2002`, PARTIAL).** Peer profiles persist bounded first-heard
  epoch-ms and two-bucket 24-hour lookup failure/event counters with lazy
  rotation, saturation and conservative NetDb attribution (known direct
  responder or unambiguous single-peer fallback). The pure analyzer adds
  Java floodfill-only first-heard/lookup-failure points and retains
  per-reason point values with bounded plain-text reason sanitization.
  Opt-in blocking adds timed exact literal-address bans (1024 IPv4/256
  IPv6, max-expiry merge, no unexpired eviction, own/reserved/private/
  loopback/multicast and hostname rejection without DNS) alongside 512
  router-hash bans, enforcing combined `IsBlockedAddress` across
  transport/NTCP2/SSU2/NetDb paths with count-only logging. The new pure
  `SybilPersistence` module implements Java `PersistSybil` report gzip,
  blocklist parse/format/merge with five-minute grace, retention planner
  and canonical literal/no-DNS key classification. Protocol v8 artifact
  kinds 15/16, private classes 22/23 and bounded report listing are
  wired; daemon options `sybil.persistreports`, `sybil.retentionhours`,
  `sybil.loadblocklist` and `sybil.persistblocklist` drive stop-gated
  report/blocklist callbacks, persisted-cadence resume, fail-closed
  max-expiry merge/write and retention removal without direct fallback or
  operand logging. Live scheduling/storage validation and UI exposure of
  persisted report status remain open.
- **Address-book conflict reconciliation (`PROP-2024`,
  IMPLEMENTED).** Subscription conflicts are retained in a bounded
  200-row `merge-conflicts.txt` sidecar (8/name, 512 KiB, sanitized
  host-only source labels, primary/alternative-aware deduping,
  prune-on-binding changes). Locked `GetConflicts`/`ResolveConflict`
  provide revision-fenced adopt through the shared replace rollback or
  dismiss without a tombstone. Typed `ADDRESS-CONFLICTS` and
  `ADMIN ADDRESS-CONFLICT-ADOPT/KEEP` verbs, TUI Destinations `c` review
  with confirmations and four catalog strings are wired. Android now
  exposes the same all-or-nothing snapshot parser and confirmed
  adopt/keep dialogs through the closed review allowlist, revision
  prefix checks, JNI admission and four localized catalogs. SusiDNS
  source-book browsing beyond conflict resolution remains a separate
  feature gap.
- **Blind-data cache (`PROP-2005`, PARTIAL).** Added raw-SPK
  `BlindedPublicKey` validation and a bounded 64-entry `BlindCache` with
  forward unblinded-key, destination-hash and current-day reverse
  store-hash mappings, explicit UTC-date rollover, deterministic oldest
  eviction and `SecureBytes` secret/auth storage. NetDb owns the cache
  with lazy daily rollover/prune; I2CP BlindingInfo uses the shared
  store; NetDb/Destination decrypt cached encrypted LeaseSet2 entries and
  install the inner LeaseSet under its destination hash,
  destination-bearing entries map send lookups to the current blinded
  store key, and b33 cache misses create bounded default entries with
  Java-style lifetimes plus the cached-destination HostReply shortcut.
  The explicit empty-FLAG_SECRET marker now survives I2CP/cache
  conversions and fails closed for derivation/decryption; wire blind
  types are preserved/validated instead of coerced. A pure bounded Java
  `router.blindcache.dat` codec (64 entries/64 KiB/2048-byte line,
  canonical base64/identity/timestamp checks, `StateRevision`) is present;
  atomic artifact storage/lifecycle wiring, empty-marker non-round-trip
  handling at the file boundary and live Java differential evidence
  remain open.
- **Regression and static contracts.** Android creation metadata JNI
  signatures, SAF metadata envelope bounds, four-catalog strings, V2
  protocol bounds, I2CP request receipts, Sybil profile/address bans,
  address conflicts, blind-cache bounds and TUI conflict verbs are pinned
  in `tests/check-control-security.cmake`; owning skills and user/TUI/
  IPC/interoperability docs were synchronized.

Prepared tests include new `test-blind-cache` and extended
`test-torrents-creator`, `test-tui-protocol`, `test-tui-terminal`,
`test-addressbook-{admin,merge,persistence}`, `test-artifact-storage`,
`test-datastorage-worker`, `test-i2cp-session-lifecycle`,
`test-sybil-analysis`, `test-blocklist-enforce`,
`test-router-profile-{storage,race}`, `test-netdb-dsrm-correlation`,
`test-torrents-scheduler` and Android `TorrentControlTest`/
`TorrentMetadataJniTest`. No compiler, CTest, Gradle/device, Java peer,
package or workflow was run for this worktree.

- **Blind-cache integration (`PROP-2005` partial continuation).** NetDb
  owns the shared bounded blind cache with lazy UTC rollover/prune; I2CP
  BlindingInfo uses the shared store with explicit ms↔seconds expiry
  conversion; NetDb and Destination decrypt cached encrypted LeaseSet2
  entries into standalone inner destination entries and create
  FLAG_BLINDED mappings; destination-bearing entries forward send lookups
  to the current blinded store key. Tests extended in
  `test-i2cp-blinding-info`, `test-i2cp-b33-lookup` and
  `test-leaseset-encrypted-freshness`. Java `router.blindcache.dat`
  persistence wiring remains open; the pure codec, secret marker and wire
  blind-type fail-closed work are recorded in the static-2026-12-25e
  section below.

## December 25e static continuation

All items below are Implemented / static, Pending CI compilation and
Pending CI tests; no current-worktree dynamic validation exists. Historical
4.1.0 and earlier run evidence remains on its exact commits only.

- **Torrent creation web seeds (`PROP-2015`, IMPLEMENTED).**
  `TORRENT-CREATE-V3` adds optional BEP 19 `webSeedCount webSeedURL...`
  between metadata and source while V1/V2 remain compatible. Up to 32
  distinct 1..2048-byte I2P HTTP URLs are validated by the shared
  authority before traversal/hashing/admission, encoded `url-list` is
  capped at 16 KiB, private combinations are rejected and `url-list` is
  emitted once and preserved on rewrites. TUI `N` uses V3; Android sends
  V3 with optional fields and carries seeds in a closed `v2` SAF envelope
  (`v1` remains decodable); JNI `buildTorrentMetadata` extends with
  `webSeedBytes`/`jbyteArray` across Java, header and C++. Tests:
  `test-torrents-creator`, `test-tui-protocol`,
  `test-torrents-admission`, `TorrentControlTest`,
  `TorrentMetadataJniTest`.
- **Android address-book conflict view (`PROP-2024`, IMPLEMENTED).**
  The Android address-book screen requests `ADDRESS-CONFLICTS 200`, parses
  the snapshot all-or-nothing with mirrored host/label/source rules,
  binds confirmed adopt/keep actions to the captured revision, name and
  offered 32-byte label, and reports success/queue/failure without
  automatic replay. The closed review/JNI allowlist admits only these
  verbs and nonzero revisions; 16 strings exist in four catalogs.
- **Blind-cache marker and bounded Java file codec (`PROP-2005`,
  PARTIAL).** `secretRequired`/FLAG_SECRET presence (including empty
  required secrets) survives cache/I2CP conversions, fails closed in
  cache-derived keys/decryption and never derives an unsecreted key.
  Wire blind types are preserved and unsupported types rejected instead of
  coerced. `BlindCache::SerializePersisted`/`LoadPersisted` implement the
  Java 8-field header/file format with 64-entry/64 KiB/2048-byte line
  caps, canonical base64/identity/timestamp validation, cleansing and
  `StateRevision`; the Java file cannot represent an empty marker (reload
  loses it) and millisecond boundaries convert to whole seconds. Atomic
  artifact `router.blindcache.dat` storage/lifecycle wiring remains open.
- **LeaseSet receipt separation and destination cache bounds
  (`PROP-2006`, PARTIAL).** Immutable receipt metadata
  (`receivedAsPublished`, `receivedAsReply`, optional `receivedBy`) lives
  outside shared LeaseSet objects; candidates validate before duplicate
  merge with Java precedence; lookups answer only current public entries
  received as published; reply-only entries survive cap trimming;
  encrypted-LS2 inner entries carry default all-false receipts; the
  destination cache is capped at 750 entries and duplicate/older pending
  completions return the cached LeaseSet instead of null. Main NetDb still
  has no pending LeaseSet request index (all main-cache stores are
  unsolicited publications), and legacy type-21/non-ID correlation remain
  open. Future Java-master `9b12ffe` is also adopted through
  `ShouldAnswerCachedRouterInfo` (non-self cached RouterInfo replies only
  from floodfill with fresh expiry; own RI and LeaseSet replies
  unchanged).
- **Sybil persistence compatibility and daemon controls (`PROP-2002`,
  PARTIAL).** `SybilPersistence` provides strict bounded gzip, Java
  report parse/serialize (4096 entries, 64 KiB line, 16 reasons, canonical
  44-char hash, finite doubles, exact `&#x25;` handling), blocklist
  parse/format/merge (1 MiB, 1024-byte line, 16384 entries, canonical
  literal/hash keys, 5-minute grace, no DNS) and retention planner
  (nonpositive disables, max(age,2*frequency), 60 s floor, 1024 deletes).
  Reasons retain per-reason points and plain-text sanitization. Protocol
  v8 adds artifact kinds 15/16 (`sybil-analysis/blocklist-sybil.txt` with
  `SYB0` absence marker; canonical `sybil-analysis/results/sybil-<uint64>.txt.gz`),
  private classes 22/23, nested no-follow directory validation, peer-owned
  direct creation and bounded newest-first listing (types 48/49; 4096
  scan/1024 return; 96-byte selector ceiling with v6/v7 fences). Daemon
  options `sybil.persistreports`, `sybil.retentionhours`,
  `sybil.loadblocklist` and `sybil.persistblocklist` drive stop-gated
  callbacks with exception isolation, persisted-cadence resume,
  fail-closed direct/delegated reads, max-expiry merges without direct
  fallback and retention removal; report/blocklist operand logging is
  prohibited. Live scheduling/storage validation and UI exposure of
  persisted report state remain open.
- **Native and Android identity visual aids (`PROP-2026`,
  IMPLEMENTED).** `IDENTITY-ART` (RandomArt) and `IDENTITY-ICON`
  (native-derived Identicon descriptor/geometry) are read-only
  `router`/`service <ticket>` requests with strict 8 KiB canonical payload
  validation. TUI `i`/`p` displays no-wrap 11x19 RandomArt with
  narrow/short fallback and trust wording; Android public server address
  dialogs show QR, selectable address, Canvas `IdenticonView` and
  monospace RandomArt with localized trust/unavailable strings. No
  WebView/SVG/HTML or terminal Identicon approximation is used.

Prepared tests added or extended: `test-sybil-persistence`,
`test-sybil-integration`, `test-blind-cache`,
`test-artifact-storage`, `test-datastorage-*`,
`test-privsep-protocol`, `test-tui-protocol`, `test-tui-terminal`,
`test-torrents-{creator,admission}`, `test-netdb-store-lookup-hardening`,
`test-leaseset-encrypted-freshness`, `test-destination-leaseset-session`,
`test-i2cp-{blinding-info,b33-lookup}`, Android
`TorrentControlTest`, `TorrentMetadataJniTest`, `RuntimeAdminPolicyTest`,
`RouterControlOpTest`, `RouterControlCodecTest` and
`RuntimeAdminParityTest`. `tests/check-control-security.cmake`, parity
data, `AGENTS.md`, `docs/security/{ipc-protocol,process-capabilities}.md`,
configuration/TUI/torrent/interoperability docs and owning skills were
synchronized. No compiler, CTest, Gradle/device, Java peer, package,
checker execution or workflow ran for this worktree.

## December 26 static parity and hardening continuation (2026-12-26, static)

All items below are Implemented / static or Partially implemented / static,
Pending CI compilation and Pending CI tests; no current-worktree compiler,
CTest, Gradle/device, Java peer, package, service, validator or workflow was
run. Stable target remains Java 2.14.1; future-master/upstream items are
marked separately.

- **Upstream/Java master (`PROP-2070`, IMPLEMENTED, future hardening):**
  reviewed upstream `faa9106..a45a0000` and Java master `9b12ffe..92abed93`.
  Inbound NEXT_KEY pending replacement is rejected for 30 monotonic seconds,
  after which a fully validated older pending tagset may be replaced with
  timestamp clearing on promotion/reset/termination; non-floodfill routers
  may answer fresh cached floodfill RouterInfo replies while own, hidden,
  unreachable and expiry rules remain. Stable 2.14.1 parity is not changed.
- **Windows supervisor/capabilities (`PROP-2072`, IMPLEMENTED):** opt-in
  single-use `StartMonitor` jthread with reseed-verifier refusal, monitor->
  lifecycle lock order and join-before-reset; daemon log/router-storage
  wiring; Network `FdPassSend` for Linux stream relay and explicit IPC-only
  Admin role. Core network+write legacy gap remains explicit; Windows
  runtime evidence pending.
- **Android roles and SU3 sealing (`PROP-2073`, IMPLEMENTED):**
  `AdmitProcessRole` guards router-only JNI entries with closed exemptions;
  `Su3Verifier` claims role and installs shared no-new-privs/TSYNC seccomp
  before crypto; SAF broker reuses helper; host role matrix tests added;
  device/CheckJNI validation pending.
- **Mail (`PROP-2010`, `PROP-2023`, PARTIAL):** read-only POP3 CAPA/STAT/
  LIST/UIDL/TOP-to-RETR, dot unstuffing, canonical UIDL, bounded lines/
  messages/256 KiB message, sanitized headers and inert attachment
  descriptors; no DELE, HTML, resource fetch, attachment write or retained
  credential. Cache, folders, deletion and background checks remain open.
- **LeaseSet/NetDb/I2CP (`PROP-2006`, PARTIAL):** main NetDb 4096-entry
  pending lookup table with monotonic generations/deadlines/replay fences and
  restart clearing; Rejected/Installed/Duplicate outcomes preserve bool
  APIs; DatabaseStore RAR/RAP receipts derive only from pending state; I2CP
  bounded GetDate version, Java comparator and legacy type-21 vs type-37
  selection with shared fudge/end date. Residual: main lookup dispatch
  callers, per-client sub-DB, wire late-response ambiguity.
- **BlindCache (`PROP-2005`, IMPLEMENTED):** private artifact kind 17
  `router.blindcache.dat` (64 KiB, chunked, atomic private, `BLC0` marker,
  class 24), strict direct/delegated reads and cleansing, revisioned codec
  rejecting empty required-secret markers, NetDb Start-only load, damage
  write suppression, coalesced authoritative saves outside cache lock, retry
  and no Stop/destructor writes. Live Java vectors remain pending.
- **SSU2 keepalive (`PROP-2071`, IMPLEMENTED):** bounded firewall timer and
  pure policy with non-activity padding-only pings preserving idle expiry;
  ACK-only broad-accounting residual documented; live timer/Java peer
  validation pending.
- **I2PSnark (`PROP-2074`, `PROP-2075`, `PROP-2076`, IMPLEMENTED):**
  per-tunnel layered session->torrent->peer shaping with config-only keys and
  atomic debit; flat default + opt-in ordered BEP 12 tracker tiers, public
  metadata-only open trackers, bounded <=36 tracker-to-local-DHT seeding;
  AIMD request pipeline within native 8..24 ceiling preserving native expiry,
  leases, Fast/endgame/CANCEL. Global multi-tunnel coordinator, runtime
  layered UI and live tracker/DHT/peer evidence remain open.
- **Android SAF creation (`PROP-2077`, IMPLEMENTED):** AIDL v5 broker
  creation jobs (2 jobs, 8 MiB/16 KiB chunks, 30 min/30 s/60 s/5 s/120 s
  bounds), owner/generation/control/token binding, ioLock-contained provider
  work with authority/grant/resource-close gates, old-control cancellation
  and no replay/process retirement; RouterService temporary grant lease,
  epoch-fenced polling/progress; closed v3 tiered envelope, flat/tier:URL UI,
  16 KiB..64 MiB pieces and Router/StorageBroker-only tiered JNI builder.
  Device/provider slow/ignore-cancel/death/rebind evidence pending.
- **Packaging (`PROP-2078`, IMPLEMENTED):** local unpublished Gentoo EAPI8/
  account/one-service ebuild, Nix/NixOS package+disabled module, GNU Guix
  package+Shepherd service templates, Windows CHM/runtime-licence/APPDATA
  contract, blocked FreeBSD/macOS records and checker/mutation updates.
  Host validation and distribution publication remain pending.
- **Audit/contracts (`AUDIT-DEC26`, IMPLEMENTED):** corrected MIME helper
  qualification, NetDb duplicate-order/RAR test separation, identity visual
  matcher code forms, `std::uintmax_t{1}` link comparisons, focused MSVC
  Sybil coverage; `check-control-security.cmake` Dec 26 source pins; AGENTS/
  skills/docs/parity rows/TODO/PROGRESS synchronized. No dynamic validation
  exists; CodeQL default setup was disabled on 2026-12-31 and validation
  remains pending supervisor approval.

## December 26 I2PTunnel/proxy parity continuation (static)

All rows below are **Implemented / static**, **Pending CI compilation** and
**Pending CI tests**; no localization/compilation/test/Java-peer/workflow
evidence exists for this worktree.

| ID | State | Scope and acceptance |
|---|---|---|
| PARITY-DEC26-15 / CONC-031 | Implemented / static; Pending CI compilation; Pending CI tests | Streaming persistent acceptors and owner-scoped admission/HTTP/rejection policies use owner tokens; `SetAcceptorWithPolicy` publishes callback and policy atomically, replacement/reset clears owned policy, and I2PServerTunnel and SAM STREAM FORWARD/ACCEPT revoke only their exact registration, preserving successors through stop/restart and rollback; SAM clears consumed one-shot tokens before rearm. Tests: extended `test-i2ptunnel-stop`, `test-streaming-accept-race`, `test-sam-stream-lifecycle`; static pins in `check-control-security.cmake`. |
| PARITY-DEC26-16 / PARITY-019 | Implemented / static; Pending CI compilation; Pending CI tests | Explicit HTTP/SOCKS section auth isolated from global config/accounts with literal dotted `auth.*` keys (Basic/Digest, realm, delay); SOCKS `ipmapping.<ip>=<domain>` bounded/canonical/no-DNS with malformed-prefix rejection; Java aliases; local-upstream handshake deadline retained and asynchronous SOCKS upstream-success/coalesced-payload handoff with deadline/error checks. Tests: `test-proxy-auth` (POSIX loopback async success/coalesced/auth-failure/timeout), `test-socks-resolve`, `test-i2ptunnel-targets` (config-load propagation). Open: Java config import/export, full auth/outproxy/hash and DCC/proxy.i2p local-page parity. |
| PARITY-DEC26-17 / INT-011 | Prepared / not executed | New isolated Java 2.14.1 ↔ native I2PTunnel/proxy matrix (`I2PTunnelExchange.java`, `tunnel-proxy-exchange.sh`, `proxy-service-probe.pl`), six positive HTTP/TCP/proxy/client directions, twelve loopback/private/documentation-clearnet denial controls (six per side; no outproxy configured), netid 42/loopback isolation and temp private keys (Java HTTP proxy transient). Failure diagnostics go to stderr; shell-syntax/static pins prepared; no dynamic evidence. |

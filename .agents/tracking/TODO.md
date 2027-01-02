<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: TODO.

Documents project documentation.

-->

# Master TODO

## REG-0516 — Terminal output for Git paths

Under CONT-4506, check that a Git file name cannot add a diagnostic line.
Keep the original path in the JSON record. The coordinator prepared the
Perl checks for [VALIDATION-4541](PENDING-VALIDATIONS.md). Review both
output formats and the exit code before closing this item.

Use the [cumulative work register](TASKS.md) for current ownership,
dependencies and next actions across requests. This file owns detailed
backlog entries and historical IDs. Reconcile dated claims with current
source and [validation evidence](PENDING-VALIDATIONS.md) before closing them.

**Release note (January 1, 2027):** OpenI2Pd 4.3.0 is published as stable/latest from signed annotated tag `v4.3.0` (object `f10597a4aa577bb576b607ceaa308306e1ce0616`) on validated commit `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`; all 18 required manual workflows passed and all 104 public assets were verified. See [release evidence](../../docs/releases/4.3.0.md#release-evidence) and [published validation evidence](PENDING-VALIDATIONS.md#published-430-exact-sha-evidence-2027-01-01). Dated entries below that describe 4.3.0 as an unpublished candidate or pending tag/artifacts are historical snapshots; residual manual visual/PE/installer/device and optional-client/lane checks remain pending. **OpenI2Pd 4.3.1 maintenance preparation is in progress** under `REL-4501`/`BRAND-4501` with pending `VALIDATION-4538`, `VALIDATION-4539` and `VALIDATION-4540` (GitHub-managed CodeQL default setup restored 2027-01-02 for `actions`, `c-cpp`, `go`, `java-kotlin`, `ruby`; automatic push/schedule scanning recorded separately while repository workflows remain manual-only): exact visible `OpenI2Pd` naming, preserved technical identifiers/vector wordmark/`logo-original.png`, version/Android/packaging 4.3.1, `4.3.1 -> 4.3.0` predecessor source rule, v4.3.0 recovery baseline, CI social-preview artifact, corrected Perl::Critic regexes, the `irc/Otr.cpp` `FileCloser` deleter for GCC `-Wignored-attributes` and the `QuoteImapFolder` rename clearing CodeQL alert #7; no `v4.3.1` tag, asset or complete dynamic validation result exists yet. Candidate `54e3c4da9` was superseded before publication by the final warning/CodeQL corrections.

**Path note (December 31, 2026 reconciliation):** dated historical entries
below that mention `docs/ci/*` or `docs/parity*` refer to paths that were
later moved under `.agents/audits/ci/` and `.agents/audits/parity/`
(public `docs/ci.md` remains current); current registers use the `.agents`
paths. Historical file lists are otherwise preserved.

## December 31, 2026 committed series and dirty-front reconciliation (static)

Repository state: HEAD `ccf8b97d2b2de8959c9174c1c4903334d33223b3` (1850
commits) equals `origin/main`. Reconciled committed series: `de65aa36d`,
`d968bb0f3`, `aa8c42e0c`, `7cc373267`, `6a2e6d762` (UI/branding),
`5009f5ac6` (Snark static parse), `6de706c2a` (SEC-4503 TLS credentials),
`d3a176029` (SU3 DSA-SHA1) and `ccf8b97d2` (test namespace compile fixes).
Earlier 2026-12-30 work written below as uncommitted on `9eea32d8d`,
`13b3a4b64` or `80cc108b8` is now included in that committed history; the
current worktree is a dirty unpublished descendant; the final
reconciliation snapshot has 212 paths (211 tracked modifications plus one
untracked Android test), and concurrent docs/skills/tracking writers may
still have been finishing when counted, so recheck `git status` before
relying on the number.

The dirty front is recorded as REG-0489 through REG-0513 and
VALIDATION-4515 through VALIDATION-4535, with packages SNARK-4503,
SEC-4508, PROTO-4511, PROTO-4512, PROTO-4513, CONC-4510, IPC-4505,
STORE-4502, AND-4505, HARDEN-4503, MAIL-4504, FEAT-0448, PKG-4501,
DOC-4505, CRY-4502, TEST-4502 and AUD-4501. It covers Snark helper/harness
fixes, SEC-4503 const `X509_NAME` test fix, clove/I2NP/RouterInfo/NetDb
parity, AddressBook signed ordinary properties, Android internal-first
data-dir migration plus inverse-audit port normalization/reseed/lock/fd/
tombstone/selection fixes, HTTP proxy parity, Linux supervisor namespace/
cgroup env wiring, TUI semantic commands/scopes/secret history, I2PControl
parity/Host/IDs/Null/Token, mail zero-byte/empty/wipe/display safety,
Streaming/Datagram UTF-16 ordered options, I2PTunnel Java config parity,
Windows desktop orderly session shutdown, static package Recommends,
RouterInfo diagnostic accessor/NetDb final test fixes, final
docs/skills synchronization with explicit Windows/ReactOS/FreeDOS/package
boundary records, and final integration scan fixes for HTTP interop
negative 503 expectations, I2PTunnel authenticated/unauthenticated
compression fixtures and RouterInfo legacy NTCP2 IPv4 fallback
(REG-0513/VALIDATION-4535). Each new row is static and pending authorized CI, not
validated. Existing CI evidence is failure-only: run `52887020976` on
`ccf8b97d2` reported supervisor/install-component success but OpenSSL 3/4
Java interop failed only `snark-interop-static` on the old helper
variable-name dereference (fixed uncommitted) and the reduced build failed
`test-i2pcontrol-credential.cpp:128` on const `X509_NAME` compile (fixed
uncommitted); earlier run `52883791508` failed compile errors fixed in
`ccf8b97d2`/`5009f5ac6`. No compiler, test, validator, script, generator,
workflow, commit or push ran for this reconciliation. Latest published
release remains v4.2.0; no `v4.3.0` tag exists.

## December 30 documentation split, subagent integration and comment-only review (static)

Public guides are separated from operational records: human documentation
lives under `docs/` (including the new compatibility, maintainer, security
and user-guide pages with updated MkDocs navigation and public-only links),
while internal audit/parity/validation registers live under
`.agents/audits/{feature-parity,interoperability,build-regressions,security,ci}`.
The moved registers were merged with the prior internal histories (REG
entries through REG-0485), duplicate public summaries were removed and all
internal/public links and checker paths were repaired.

All 13 subagents returned and were integrated: opt-in OpenPGP packaging
(Fedora RPM/Nix/Guix), bounded read-only selectable IMAP folder
(`--imap-folder`), netDb/LeaseSet/I2CP parity corrections (REG-0485), the
inverse audit, MIME/RFC 2231/Android and mail/IRC/OTR reviewers, and
document/security/maintainer/tool/comment reviewers. Prepared manual cases
are VALIDATION-4510 (netDb/LeaseSet/I2CP), VALIDATION-4511 (IMAP folder and
OpenPGP packaging) and VALIDATION-4512 (documentation/navigation/skills and
comment-only review), all `AWAITING_SUPERVISOR_APPROVAL`. No local build,
test, validator, script, workflow or Git write ran. Residual gaps and
external blockers remain unchanged; see [TASKS](TASKS.md),
[DEPENDENCIES](DEPENDENCIES.md), [BLOCKERS](BLOCKERS.md) and
[PENDING-VALIDATIONS](PENDING-VALIDATIONS.md).

## December 30 mail/IRC modernization and parity pass (historical snapshot on `9eea32d8d`; now committed through `ccf8b97d2`)

Read-only audits covered mail/SusiMail architecture and protocols, IRC/IRCv3,
OTR/credentials/privilege separation, TUI/input profiles, Android, CMake/
packaging/docs/tests and portability references. The resulting static pass is
recorded as REG-0481–REG-0484 with prepared case VALIDATION-4509 (all
AWAITING_SUPERVISOR_APPROVAL; no local build, test, validator, script,
emulator, workflow dispatch or Git write).

- **Mail**: SMTP prefers advertised AUTH LOGIN and falls back to two-step
  AUTH PLAIN; RCPT accepts 250/251/252; zero-length/header-only messages and
  empty bodies are admitted; RFC 2231 single/continued display labels are
  decoded with contiguous homogeneous parts; HTML keeps safe http(s)/mailto
  links as visible bracketed text and ignores suppressed anchor endings;
  PGP/MIME security leaves validate structurally but never become exportable
  attachments; `Message` is move-only with destructor cleansing; Submissions
  wipe on every path; Sent eviction, contacts, account uniqueness and OpenPGP
  Windows cancellation/OpenBSD closefrom were corrected. Android mirrors
  AUTH PLAIN/251/252, safe HTML projection, Reply All (visible recipients
  only), `MailHtml`, and four-locale strings.
- **IRC/OTR**: configured `--alt-nick` is a one-shot registration fallback;
  unknown `CASEMAPPING` is nonfatal; `CHANTYPES` accepts `+`/`!`; queued
  lines for retired peers/self part/kick are canceled; OTR survives a
  confirmed nickname change and admits unsolicited bounded private queries;
  libotr poll-generated frames are captured, validated, fragmented and
  drained through `Tick`; `MaxFrame` fits direct line limits while outgoing
  fragments retain their smaller budget; `USER` normalization follows Java;
  IRCv3 adds `invite-notify`, `chghost`, `userhost-in-names` and
  `standard-replies`, with host metadata not retained and `Invite` events
  mapped through the isolated wire/Android presentation and four locales.
- **TUI/isolation/build/docs**: mail confirmations use the active Vi/Emacs
  profile, optional disabled features warn instead of silently ignoring,
  the OpenPGP public-key screen is reachable, IRC selections and page
  navigation are visible, and `CredentialProtection` reports
  `BLOCKED_BY_PLATFORM` where no native adapter is wired. CMake gates
  OpenPGP/OTR on experimental ReactOS and reports optional component status;
  documentation includes a [mail overview](../../docs/user-guide/mail/README.md),
  package/dependency manuals and SusiMail/native mail, Java IRC filter,
  independent OTRv3 and PGP/MIME interoperability scenario rows.
- **Residual work**: live service/TLS/STARTTLS/STLS, POP3 DELE/SASL/APOP,
  advanced IMAP, persistent accounts/folders/caches, Android OTR/OpenPGP/
  multi-network/background sessions and real TUI embedding of the optional
  clients remain open. All dynamic checks remain pending an authorized exact
  published descendant.

## December 30 independent static audit follow-up (SEC-4507)

Six parallel read-only audits and independent reviews produced corrections
recorded as REG-0465–REG-0480 and prepared case VALIDATION-4508 (all
AWAITING_SUPERVISOR_APPROVAL). Areas: torrent RPC/comments/DHT/limits/
verification/SAF, interop harness and historical evidence/registers,
TUI status/i18n/FreeDOS, canonical HTTP/SOCKS IPv6/embedded forms, SAM
pending-resolution pipelining, SSU2/LeaseSet2/NTCP2 hidden own-key lookup,
OTR pending SMP frames/session handling, directory durability helper,
Android UI/accessibility/theme/exported-permission checks, OpenBSD minimal
stdio channel policy (audit `unix` broadening rejected using official
pledge mapping and ReseedVerifier evidence), Android/Windows packaging
checks, MSYS2 DLL closure and upstream `2b9d7aec` ledger alignment.
Residuals: dynamic validation on an exact published descendant, Android
device/SAF/accessibility evidence, Windows service-account SACL/token
runtime behavior, OpenBSD 7.7–8.0 VM checks, parser 2.14.1 differential
corpus, mixed Java scenarios and broader live I2PSnark coverage remain open.
No local build/test/validator/script/workflow or Git write occurred.

## December 30 security, isolation, privacy and portability pass (static)

Cumulative static work originally prepared on the then-uncommitted feature
pass over `9eea32d8d` (now committed through `ccf8b97d2`; current dirty
descendant disclaimed at the top): SEC-4504 TUI/CLI effective status
distinctions; AND-4504
Android manifest/XML/export/status hardening; HARDEN-4502 Linux/OpenBSD/
FreeBSD/Windows isolation and PORT-4505 Windows/macOS portability/
capability status; SEC-4505 core SAM/BOB/OTR/proxy/Sybil/mail/log/TUI
audit corrections; SEC-4506 hardened packaging recipes, IRC example
identity/port separation, SysVinit directory validation and SELinux doc
version. Prepared cases are REG-0462–REG-0464 and VALIDATION-4507.
Deferred/residual items: OpenBSD production transport stays
`SOCK_SEQPACKET` (imsg adapter only, 16 KiB ceiling); Linux cgroup limits
are not wired into workers and write ordering is not transactional; Windows
AppContainer/LPAC, runtime service and MSYS2/MSVC validation remain
pending; macOS has no sandbox/XPC/Keychain backend; Android status is
manifest-declaration only; mail Windows staging leaf deletion and broader
live mixed-client evidence remain open. No local build/test/validator/
workflow or Git write occurred.

## December 30 compile/warning follow-up pending validation

REG-0453 through REG-0455 record static compile, warning, POSIX private
storage and Android setup fixes prepared after the warning audit. Pending:
fresh authorized manual CI on the exact published candidate with
`warnings_as_errors=true`, an optional Windows client/provider compile lane
(MSYS2/Clang64 and MSVC with `I2PD_BUILD_MAIL=ON`, `I2PD_BUILD_IRC=ON`,
dynamic OTR/GPGME providers), runtime verification of Windows extended-path
`FileRenameInfo` and MSYS2 `tmpfile` deprecation behavior, and API 29 device
verification of SetupFragment rotation/stopped-completion/autostart failure
paths plus the `MainActivity.attachBaseContext` AppCompatDelegate ordering
risk. No local build, test, validator or workflow dispatch was performed.

## December 30 release reconnaissance follow-ups (post-4.3.0 candidate)

Unresolved non-blocking findings retained from read-only release audits:
review the missing upstream `contrib/certificates/family/PuszkaPandory.crt`
trust anchor before importing it and update the OpenBSD PLIST/file-header
inventory with its exact bytes; the newer `i2pd-tools` master
`75ced5002170d0224d619ed3c2930e149f991fa2` (verified 2026-12-30) remains
unimported while `tools/` and `docs/tools/provenance.md` stay on
`ca7ece8da86aa80b58fce6fa64375bfd75cbf843`; plan optional-client
SELinux/AppArmor confinement and Windows installer staging/service
registration only with separate manual validation authority; Android
Fastlane metadata now has es-ES/ru-RU/zh-CN files but needs editorial
review before store publication. The Snark JJ/JN harness now re-adds a
fresh Java receiver from saved metainfo on the manager destination, but it
needs an authorized manual Linux run before claiming the historical repair
failure fixed. Windows OpenPGP 30-second cancellation deadline and
same-UCRT provider closure still need real Windows runtime validation. New
regressions for CIDR masking, strict chunked HTTP framing, RouterInfo
duplicate/own ACK validation, fragmented raw JSON control requests and
Windows capped-log barrier handling are prepared but not run. Live Java
I2PSnark exchange failure in run `52772305414` and all fresh 4.3.0
candidate validation remain open.

## December 30 cumulative feature and integration pass (historical snapshot on `9eea32d8d`; now committed through `ccf8b97d2`)

Static-only implementation across disjoint optional-application, client,
Android, harness and packaging scopes; no builds, tests, validators or
workflow commands ran locally and nothing was committed or pushed.

- IRC/OTR: libotr shared-secret SMP (`/otr smp`, `/otr smp-abort`) with
  hidden prompt, 1..256-byte UTF-8 secrets, 120 s timeout, persisted
  verification on success and no question text display; IRCv3
  `cap-notify` and `message-tags`; NickServ/ChanServ and credential
  commands remain blocked.
- Mail: per-account in-memory contacts, multi-term inbox/draft search,
  saved-draft picker `List`, Unix owner-only single-link stage cleanup and
  Windows manual guidance; `test-mail-workspace` extended.
- Torrents: `torrent-get` real privacy/creation/origin fields and omitted
  unsupported telemetry; `session-get` real paths/bounds/sentinel;
  `torrent-set` strict fixed errors and atomic common-tracker update; new
  `test-torrents-rpc` registered in `I2PD_TORRENT_TESTS`; tutorial synced.
- SAM/BOB: asynchronous local hostname resolution for SAM UDP forward and
  BOB `inhost`/`outhost` with 60 s/8 s deadlines, generation cancellation,
  revalidation and `.i2p`/`.i2p.alt` refusal before DNS; tests prepared.
- Android: Settings autostart worker/executor failure recovery with
  localized read/change errors and generation fencing; static
  `attachBaseContext` ordering guard; Fastlane locale metadata.
- Packaging/upstream/docs: NixOS exit-75 restart contract and compatible
  hardening; Arch/Artix README 4.2.0 metadata; verified docs pin and
  tunnel/RetroShare example fixes; Fastlane header exceptions and four
  native catalog additions.
- Snark interop harness: fresh Java receiver in JJ/NJ lanes, counter
  baseline offset, native/Java seed peer-drain barriers and local timeout
  diagnostics.

Independent read-only reviews corrected REG-0456 through REG-0461:
Snark Java `Throwable`/timeout diagnostics; mail `@mail.i2p` contact
validation, stage removal recheck and Windows help wording; RPC selection
precedence/empty trackerAdd; BOB/SAM client-close probes, nickname/stop
races and numeric-like hostname refusal; IRC SMP secret parsing, timeout/
protocol abort delivery and `otrl_sm_state_free` cleanup; and blinded
example/Nix checker/documentation precision. All changes remain static;
see `PENDING-VALIDATIONS.md` and the current validation register for
manual cases. Residual feature gaps include NickServ/ChanServ credential
flows, persistent mail contacts, additional IMAP folders/folders management,
broader Transmission RPC write features, Windows leaf-delete recovery, and
live mixed-client/device evidence.

## December 30 4.3.0 release preparation (REL-4501)

Release notes, changelog, checklist, Android signing, security, packaging,
install-transition documentation and release/portability skills were
aligned statically for the 4.3.0 candidate in local unpushed commits after `d309dd6ef`.
Checksum-dependent Arch/Artix, Homebrew and RPM manifests remain pinned to
verified 4.2.0 until a real 4.3.0 source archive exists. Pending: resolve
managed CodeQL default-setup push block, configure protected
`validation-supervisor` and campaign variables, commit/publish the exact
candidate, run the full manual campaign, create signed `v4.3.0` and verify
published artifacts. No build, test, validator, dispatch, tag or release
was executed.

## December 30 Windows optional apps and experimental portability

PORT-4504 implements static shared adapters and Windows mail/IRC/OTR/OpenPGP
source paths, bounded eight-client Windows TUI pipe, ReactOS experimental
gate and fail-closed FreeDOS/remote-client gates. These optional Windows
clients are documented as source-only/unbundled in the 4.3.0 release notes
and are not staged by the Windows release helper. Pending: manual Windows
builds/tests for clients/providers, Unicode/ACL/reparse/console checks,
provider DLL/licence packaging, a separate reviewed Windows OpenPGP helper
process, and any future authorized ReactOS/FreeDOS toolchain or remote
gateway. See `docs/platforms/compatibility.md`,
`docs/architecture/platform-capabilities.md` and
`PENDING-VALIDATIONS.md`; no build, test or workflow was executed.

## December 30 static review follow-up

The source corrections REG-0439 through REG-0448 in
[BUILD-REGRESSIONS](../../.agents/audits/build-regressions/BUILD-REGRESSIONS.md) have regression
fixtures prepared: destination pre-start listeners, unterminated address
origin sidecars, direct-garlic sender authority and go-away RouterInfo,
CSPRNG failure paths, TUI per-verb receipt fields, Android autostart
independence, PGP/MIME shared part budget and Unix/CI inventories. Check
them in the supervisor campaign described by
[PENDING-VALIDATIONS](../../.agents/audits/ci/PENDING-VALIDATIONS.md). No build or
runtime result exists for the worktree.

The subsequent historical pass (now committed through `ccf8b97d2`) adds REG-0449 through REG-0452 and
VALIDATION-0449 through VALIDATION-0452: extended tunnel-test/SSU2
fail-closed boundaries, destination start rollback, post-parse netDb
go-away and nested-garlic rejection; Windows ancestor pinning, absolute
executable validation, policy-only role refusal, LPAC/SID/reparse checks,
Linux Admin read confinement, OpenBSD imsg wipe and Apple/NetBSD RNG;
TUI accepted/error/unknown-field receipts, Android off-thread autostart;
tracker initial batching, never-announced stats, upload queue-full choke,
stable RPC table headers, UTF-8 paths and the valid-torrent admin-settings
gate for RPC/facade start/stop/reannounce and discovery. Behavioral tests
still required: nested router clove guard, destination start rollback,
SSU2 flush/provider failure, Windows reparse/absolute/LPAC/SID paths,
RPC table/UTF-8/tracker-stats/queue-full CHOKE. Residual feature gaps
remain the Windows Network/Crypto/Admin backends, OpenBSD imsg production
wiring, BOB/SAM UDP hostname resolution, the full Transmission RPC field
set and Android IRC OTR/mail OpenPGP parity.

## Active cross-component reviews

Recheck Unix MAIL-4502 snapshot lifetime, private directory separation,
locked recovery, shared file helpers and the no-provider configuration.
Trace MEM-4504 activation refusal through destination ownership and RPC
restart. Pair CRY-4501 pending writes with STORE-4501 retry ordering.

Follow CONC-4510 through the Windows desktop wait and service dispatcher.
Review CRY-4501 and the scoped stack cleanup across the immutable router
keys, ratchet decryptor and tunnel records. Keep HARDEN-4501 distinct
from the sanitizer runs in TEST-4501. Review IRC-4501 split replies
against the terminal and isolated Android service.

Trace PRIV-4503 through same-day reauthorization, cached deliveries,
retained stream and datagram paths, watcher cancellation and I2CP type 42.
Keep MEM-4504 preflight checks independent from worker authorization.
Compare the daemon scan, startup recovery and strict reload on the same
source set. Check the path contracts for router keys and cache entries
after changes to the common regular-file reader. Keep experimental
service template limits synchronized with the daemon.
For PORT-4502 and PORT-4503 inspect new native peers, FreeBSD rights,
failed initial configuration versus a restart (CONC-4509), APFS directory
aliases, lock and socket names and the CI-4502 required native cases.
Use TOOLS-4501 to track shell quoting and IPv4/IPv6 family policies.

Follow CONC-4508 from each caller through the per-waiter stop token
and explicit group cancellation. Trace STORE-4501 class 15 through
missing, unreadable and malformed profiles. Keep the two GPGME package
families separate in PGP-4501 and PKG-4501. Compare CONT-4506 membership
with TASKS after each technical state change.

Review PRIV-4502 and CONC-4507 together. A failed storage inspection
must preserve the last valid address book, and a detached callback must
lose authority across stop, replacement and restart. For PROTO-4510
check SYN retries against the actual sent queue, saved data and all
ACK generations. Recheck PROTO-4509 against both rollover directions.

Follow PGP-4501 through both provider branches, key management and the
unprivileged offline fixtures. Follow STORE-4501 through each inventory
caller and PROTO-4509 through explicit blinded lookups at UTC rollover.
UP-4501 includes partial piece scheduling and saved Streaming packets.
Use [the master register](TASKS.md) for the application-specific owners.

Follow PROTO-4508 from the signed outer LeaseSet to its aliases, expired
sessions, incoming UDP, Streaming option validation and FIN retention.
Check both signed days, including lost or replaced secrets and a stale
identity alias. Preserve the cache-only lookup on inbound packets.

Review MEM-4503 for constructor, shared destination and signed reload
behavior. Compare CONC-4506 with the exact reply set. Review IRC-4503 from
selection and listener admission through native Session and return framing.
Include the Android foreground lease in every private view replacement.
Keep the SNARK-4501 mixed-peer scenarios and SVC-4501 package upgrades
open until an authorized run records their separate results.

Follow CONC-4504 and CONC-4505 for owner replacement during lookup
and local key insertion. PROTO-4505 tracks UDP endpoint identity and
each send consumer. MAIL-4503 tracks Android listener setup and SAF.
Use [TASKS.md](TASKS.md) for the next action and current assignment.

## FEAT-0435 through FEAT-0438

The later [IPC-4501 through IPC-4503](TASKS.md) updates address the
Asio overload concern from the build audit, lifecycle review and stale
socket handling. Keep mixed-identity, capacity and restart validations
open even when the static checks match.

Keep the native embedding host alive on every refusal. Follow lease
ownership through rollback and restart, trace each association through
TCP EOF and compare tunneled referral traffic under both floodfill roles.
See [pending validations](../../.agents/audits/ci/PENDING-VALIDATIONS.md).

## FEAT-0424 through FEAT-0429

Prioritize startup and session rejection, followed by mixed SAM and
netDb observations. Implement the isolated swarm driver for TEST-4701
through TEST-4726, including the explicit open TEST-4724–4726 magnet rows. Keep the [case register](../../.agents/audits/ci/PENDING-VALIDATIONS.md)
separate from any supervisor decision.

## REG-423 — Pending CI tests

Check both cgo links and source SHAs, Windows CHM and Clang64, SSU2
restart and Android recovery. Keep interactive terminal resizing from
REG-422 open. See [pending checks](PENDING-VALIDATIONS.md).

## FMT-01 — Pending CI tests

Recheck AppArmor restrictions, interop exit cleanup, recursive Debian
payload copies and Arch, Artix and Gentoo package callbacks in CI.

Recheck JNI, Sybil, netDb, SELinux, Android signer and Gentoo inventory
source contracts on the formatted revision. Include negative mutation
fixtures. Formatting checks alone cannot confirm those assertions.

## REG-421 — Post-release regression checks

P1. Implemented / static. Review the [cases](../../.agents/audits/build-regressions/BUILD-REGRESSIONS.md)
on one main revision. Keep Neoverse-V3 startup and stalled SAF provider
recovery open until the corresponding hardware and device cases run.

## REL-420 — Published

Validated by CI on the [tagged commit](../../docs/releases/4.2.0.md#release-evidence).
Track additional platform coverage in [blockers](BLOCKERS.md). Keep live
Java torrent transfers and Android in-place migration open.

## DOC-SPLIT — Documentation ownership

P5. Implemented / static. Review the [handoff](CONTINUATION.md) and
[validation register](PENDING-VALIDATIONS.md). Require navigation,
source policy, localized command consistency, man-page rendering and
installed documentation checks. Preserve internal records in sources.

### Findings outside the documentation change

- CFG-TRUST (P0, static changes pending validation). Require fresh
  anchors at startup and peer checks before session admission. Exercise
  invalid lists, retries and reuse in VALIDATION-0428 and VALIDATION-0429.
- CLI-STATUS (P2, Compatibility review). `tools/scripts/i2pdctl` retains
  exit zero for unsupported `raw_info` methods and invalid `exec` parameter
  objects. Preserve this documented behavior unless migration is approved.
  Review consumers and `tools/tests/i2pdctl.t` before proposing a change.

- CFG-BANDWIDTH (P1, Validated by CI). See the release checks for numeric limits,
  congestion, partial transit shares, restart and class L help in the release campaign.
- UI-DESCRIPTIONS (P3, Implemented / static). Check daemon help and
  Android refresh guidance in all four locales. DrawHelp appends the
  localized description after the literal b / % shortcuts.

## December 26 lookup and storage follow-up (historical)

- DB-DEC26 and LS-DEC26 — Implemented / static. Pending CI compilation
  and Pending CI tests for routing, framing and lookup key retirement.
- SNARK-009 and AND-DEC26 — Pending CI tests for SAF selection,
  handle ownership and runtime service snapshots. Exercise process death
  after a failed commit with both possible persisted mappings.
- BREW-DEC26 — CI failure. Identify the ARM64 verification command
  and cause using the new bounded probe. See .agents/audits/build-regressions/BUILD-REGRESSIONS.md.

## 2026-12-22 static hardening continuation

- DOC-2026-12-22 — Implemented / static; Pending CI compilation; Pending CI
  tests. Documentation/comment pass and permanent agent-policy/skill
  synchronization; `validate-agent-knowledge.pl --scope worktree` and
  `check-doxygen-params.pl` pass, while dynamic documentation lanes remain
  Pending CI documentation checks.
- CORE-2026-12-22 — Implemented / static; Pending CI compilation; Pending CI
  tests. Parser/utility hardening (HTTP, Gzip, Mapping, URL, API stream
  creation, RedDSA, peer ordering, Windows path/time/X.509 edges).
- CONC-2026-12-22 — Implemented / static; Pending CI compilation; Pending CI
  tests. Ratchet key/destination snapshots, predicate queue waits and stop
  wakeups, authenticated Datagram3 promotion, Win32 COM/tray lifetime,
  client RPC/BOB/SOCKS null handling, KadDHT and PostQuantum modernization.
- PRIVSEP-2026-12-22 — Implemented / static; Pending CI compilation; Pending
  CI tests. IPC registry/send-side descriptor policy, violation-budget close,
  OpenBSD imsg ownership/policy checks, Windows pipe bounds/ConnectBound and
  stream/network worker refusal/idle behavior.
- UPSTREAM-2026-12-22 — Implemented / static; Pending CI compilation; Pending
  CI tests. Reviewed upstream `openssl` range `988ef86e..fbae70ef` (213
  commits, all SHA decisions in `docs/upstream-sync.md`); applicable fixes
  tracked for manual CI validation.
- AUDIT-2026-12-22 — Pending. Remaining high-priority static findings from
  the broad security/memory/concurrency/protocol/packaging audits (storage
  padding/promotion/SAF claims, OpenBSD/Linux/Windows isolation gaps, Android
  UI/timer/lifetime, netDb/DHT/PEX/tunnel/streaming/datagram conformance,
  i18n resources/CLI, service and packaging drift) require bounded
  implementation and manual CI validation; none is marked Validated by CI.
- CI-AUDIT-2026-12-22 — Pending (static audit only). Remaining CI coverage
  gaps identified by the manual-workflow/CTest audits include: grant-capable
  SAF provider and API 33/34 device cases plus R8-minified verification;
  Win32 COM/tray runtime and cross-user tests; OpenBSD imsg negative
  descriptor/legacy-release tests, live data/router storage workers and port
  `pkg_add`/`rcctl` validation; torrent storage fault-injection and
  PEX/DHT tunnel integration tests; static/regular RPM, static Debian
  install/upgrade, OpenBSD port, Docker runtime and non-systemd service smoke
  lanes; firewall syntax validation and fuller CLI output/dedup/budget
  vectors; live Java peer/differential exchanges; and sustained stress/soak
  lanes. None is implemented or validated here.
- CI-2026-12-22 — Implemented / static; Pending CI compilation; Pending CI
  tests. `skills-static` and `agent-maintenance.yml` run the Perl-only
  source portability guard; Win32 COM contracts are labeled, heap-diagnosed,
  uploaded and checked statically; interop peers are sanitizer-instrumented
  with report patterns; `WITH_FUZZERS` rejects `WITH_TORRENTS=OFF`; Android
  CMake matches the wrapper; pinned Windows staging copies both action files;
  static-package Pre-Depends and static-ELF patterns are pinned; timer
  recursive globs use `CMP0009 NEW`; validator infrastructure names the real
  maintenance workflow; `build-linux.yml` adds a `WITH_TORRENTS=OFF` reduced
  build/test job; Android APK verification scans every DEX and all JNI
  exports; the Java 25 probe and config guard cover API-29-safe forms;
  `workflow_call` is restricted to dedicated `reusable-*.yml` workflows with
  manual `workflow_dispatch` callers; workflow input/pin/concurrency hygiene is
  updated; new tool and i18n fixture tests plus control-log-privacy are
  registered and wired into static lanes; Android JUnit reports require the
  new unit/device regressions; sanitizers and floor builds enable mail; the
  HTTP and privsep fuzzers cover the new modes/batches; the ineffective
  `[[:space:]]` CMake regexes in the unsafe-C-function and control-security
  guards were corrected. Manual workflow evidence remains pending.

## First stable release

- REL-400 — Validated by CI. The complete manual matrix passed on
  `993377e84384c33cde1e343edfdc34dce2fcc51b`; see the
  [4.0.0 readiness register](../../docs/release/4.0.0-readiness.md) for exact
  runs, signing recovery and retained scope limitations.
- REL-401 — Validated by CI. Signed annotated tag `v4.0.0` (tag object
  `fb72c5f3b4cbf0961fc3acc3f9b7ad767230045b`) points to that exact main
  commit. The GitHub Release
  <https://github.com/daviduhden/openi2pd/releases/tag/v4.0.0> was
  published as normal latest stable on December 21, 2026 with 23 verified
  assets and aggregate `SHA256SUMS`; no version branch was created.
  Future fixes use new immutable `vX.Y.Z` tags.

## Approved parity work (2026-12-21)

PROP-001..014, PROP-101..111, PROP-113..119, PROP-201..214,
PROP-301..304, PROP-401..421, PROP-501..510, PROP-601..608 and PROP-701..703
are approved. See the [per-item register](../audits/feature-parity/FEATURE-PARITY.md).
Keep implementation and CI evidence separate. Start with the P0 delivery,
DHT, signing, hybrid transcript, TLS and SU3 contracts. Follow the
dependency column for the remaining items. Status at approval is Pending.

All 92 items have an implementation increment in [PROGRESS](PROGRESS.md).
Status remains Partially implemented / static for overall acceptance.
The PROP-302 adapter passed on 7769da7a with four records per direction.
Retain end-to-end sessions, migration and ratchet reply cases.
OpenBSD d44cfd57 passed test-sam-stream-lifecycle after 109f422c.
Keep worker isolation, device coverage and system integration separate
from individual component tests. CE-7769-01, CW-7769-01 and
RT-A732-01 passed their focused checks on 5949ae4b. Keep the original
sandbox fault attribution open. The Java exchanges in fb230bd0 cover
OpenSSL 3 and 4. Windows shard identity passed at 155db891.
Android Lint completed at d2720725. See TF-AF9D-01 for the separate
failure delivering partial status across Binder.
Track optional torrent v2 persistence separately from v1 migration.

## Native audit continuation (2026-12-21)

A read-only comparison with Java 2.14.1 (`a1c317c7`) and the post-tag
master tip (`a17a449b`, separately classified) approved
PROP-1201..PROP-1220 in the
[native audit register](../audits/feature-parity/FEATURE-PARITY.md#native-audit-continuation-2026-12-21).
The rows track implementation, CI compilation and CI tests separately.
PROP-1201, PROP-1202, PROP-1203, PROP-1204, PROP-1205, PROP-1206,
PROP-1207, PROP-1208, PROP-1209, PROP-1210, PROP-1211, PROP-1212,
PROP-1213, PROP-1214, PROP-1215, PROP-1216, PROP-1217, PROP-1218 and
PROP-1220 are Implemented / static; Pending CI compilation; Pending CI
tests. PROP-1219 is Implemented / static; Pending CI documentation checks.
Do not describe them as compiled, tested or validated until the manual CI
jobs pass on the published revision. Exact commit mapping and prepared
regressions are listed in
[PROGRESS](PROGRESS.md#native-audit-continuation-2026-12-21).

Deferred audit candidates remain outside that register and require
separate approval or design: non-floodfill DatabaseLookup local
replies/go-away RouterInfo, LeaseSet receipt/client-subDB separation,
reverse blind-data cache, secret-blinded b33/I2CP authorization, RSA
signing/key generation, Sybil analysis, client destination negative
cache, full layered torrent bandwidth policy, creation metadata options,
the Android first-run wizard and broader Android/TUI diagnostic pages.
Client-side MetaLeaseSet resolution is not a Java 2.14.1 gap (`I2P-016`
dropped).

## Configuration wizard (2026-12-20)

Run the tools regression transcripts for the 4096-byte answer boundary.
Implemented / static. Pending CI compilation and Pending CI tests.

## Published 4e6aed8d audit continuation (2026-11-20)

585 runs/85 SHAs reviewed: 214 success/305 failure/66 cancelled; 582 full
logs, one partial, two unavailable cancelled runs. Five job gaps retried:
HTTP 404, cause unproven. Latest ten workflows: nine success/one Windows
failure. Linux backend and three sanitizer suites pass 279/279; focused
10/3/9 native groups and 15 fuzz smoke pass. OpenBSD 271 pass/three root
capability skips; CLANG64 262 pass/one POSIX-only skip; MSVC 35/36.
Android 187 JVM tests pass; UI and Perl quality remain skipped. Java
checks remain 24 static/vector plus two known gaps, no live differential.
No own native warning or actual sanitizer report found in complete logs.
All five packaging jobs pass; their toolchains differ from primary lanes.

TF-112/113/114 controls are Validated by CI in executed lanes. RT-121's
No runnable debuggees error is absent; current nonzero debugger/probe
result retains the original worker failure. RT-087 remains CI failure:
KERNELBASE module identity is observed but PDB symbols are deferred; no
internal failing operation is proven.

AUDIT-4E6A-01 / RT-122: readiness arming/selection/rearm exception safety
and witnessed failure/recovery controls. AUDIT-4E6A-02 / RT-123: tracker
exact-authority rollback across timer and HTTP dispatch construction;
extended admission controls. Both Implemented / static; Pending CI
compilation; Pending CI tests. Existing native target registration,
security-memory labels and platform selections are retained.
AUDIT-4E6A-03: fixed-module forced symbol loading, closed grammar and
negative controls rejecting deferred-only load or mismatch acceptance.
Implemented / static; Pending CI tests. No containment relaxation.

Independent scoped reviews covered historical logs, C++/memory/concurrency,
crypto/I2P, IPC, torrent/storage, Android/JNI, portability and regressions.
Void HKDF/MixKey error propagation, physical provider/device evidence,
OpenSSL 4.0.x/minimum-version coverage and skipped capabilities remain
open. No local builds/configuration/tests, dispatch, commits or push.
Published evidence does not validate these unpublished corrections.


## Published dab02eb3 follow-up (2026-11-20)

575 runs/84 SHAs, 572 full logs plus one partial and two unavailable
cancelled logs; five historical job gaps retried HTTP 404. Latest ten
workflows: five success/five failure. No new compile/link blocker or own
native compiler warning found in executed lanes. Source-order TF-112 and
RT-120 controls are Validated by CI in executed native lanes; tests added
after that SHA remain Pending CI tests.

AUDIT-DAB0-01 / TF-114: per-process closed wait inventory and independent
negative fixtures; global review covers all five diagnostic waits.
Implemented / static; Pending CI tests. Mutation now occurs but another
receiver's matching substring masked the missing deadline.
AUDIT-DAB0-02 / RT-121: closed notification-only debugger exit plus
KERNELBASE load identity collection. Implemented / static; Pending CI tests.
RT-087 remains CI failure: exact new image confirms KERNELBASE
DLL_PROCESS_ATTACH failure, not its internal cause. No containment change.

Published Linux backend/sanitizer lanes: 278/279 pass, one Perl checker
failure. OpenBSD 270 pass/one failure/three root capability skips; CLANG64
261 pass/one failure/one POSIX-only skip; MSVC 35/36, RT-087 fails.
No actual sanitizer error signature found. Android 187 JVM tests pass, two
ChromeOS warnings per variant and AGP deprecation remain; device UI and
Perl quality skipped. Fifteen fuzz smoke tests and all five packaging jobs
pass. Java checks remain static/vectors, not live differential evidence.
Historical void HKDF propagation, dedicated OpenSSL 4.0.x coverage and
physical provider/device/capability evidence remain open.

No local compilation, build configuration or tests; no dispatch, commit
or push. Local corrections require manual CI on their own revision.


## Published ad9514b5 audit continuation (2026-11-20)

565 runs /83 SHAs reviewed; 562 full logs, one partial, two unavailable
cancelled runs; five missing job logs remain HTTP 404. Latest batch has five
successful and five failed workflows. No own native compiler warning or
new compile/link blocker was found in executed lanes. CW-036 and Android
Lifecycle notice corrections are Validated by CI for their executed lanes.

AUDIT-AD95-01 / TF-112: named peer completion source-contract correction.
AUDIT-AD95-02 / TF-113: absolute-wait mutation and independent witnessed
loader/registry negatives. Both Implemented / static; Pending CI tests.
AUDIT-AD95-03 / RT-120: enclosing dial dispatch rollback by generation,
ID and live instance; extended existing admission fixture and source-order
contract. Implemented / static; Pending CI compilation; Pending CI tests.

Published branch/sanitizer suites each select 279: 277 pass/two static-check
failures. OpenBSD 269 pass/two failures/three skips; CLANG64 260 pass/two
failures/one skip. MSVC 35/36: RT-087 remains CI failure. Exact loader snaps
now identify KERNELBASE DLL_PROCESS_ATTACH failure; its internal cause and
the relationship to conhost denial remain unresolved. Collector no-runnable
exit-command status is separate. Android 187 JVM tests pass, 15 fuzz smoke
pass, all five packaging jobs pass. Java checks remain static/vectors,
not live differential execution; UI and Perl quality are skipped.

Prepared regressions were not executed locally. No compilation, build
configuration, tests, workflow dispatch, commits or push in this audit.
Historical results do not validate current unpublished corrections.


## Published 4e524d06 follow-up (2026-11-20)

History reviewed: 555 runs / 82 SHAs, 552 full logs, one partial and two
unavailable cancelled logs. Five missing job logs remain HTTP 404. Latest
ten runs: nine success, Windows MSVC RT-087 remains CI failure (34/35).
Linux backend/sanitizer suites pass 278 selections; OpenBSD 270/3 skipped,
CLANG64 261/1 skipped, Android 187 JVM tests; UI and Perl quality skipped.
Java vectors are not differential interoperability. Packaging apt blockers
are absent in executed successful jobs.

AUDIT-4E52-01: CW-036 conditional count warning correction, Implemented /
static; Pending CI compilation. AUDIT-4E52-02: RT-118 atomic stream indexes,
identity-bound retirement and refusal completion, Implemented / static;
Pending CI compilation; Pending CI tests. New test-streaming-registration
is security-memory, default shared test timeout, no fixed temporary paths;
prepared MSVC selection 36 versus 35 published. AUDIT-4E52-03: prelaunch
loader snaps with exact registry restoration, Implemented / static; Pending
CI tests; RT-087 root cause remains unresolved. AUDIT-4E52-04: Lifecycle
ViewModel/LiveData 2.11.1 pins, Implemented / static; Pending CI compilation
and Pending CI tests. ChromeOS ABI/AGP notices remain open.

Independent reviews covered history, C++ warnings, memory, concurrency,
crypto/I2P, IPC, torrent/storage, Android/JNI, portability and regression
integration. General asynchronous provider/allocation exception completion,
Stop affinity, void HKDF failure propagation and device/provider evidence
remain open. No local compilation or tests, dispatch, commit or push.


Latest audit at published 35da66ad: 525 runs / 79 SHAs (170 success,
289 failure, 66 cancelled), eight successful workflows and two runtime
failures. Linux/sanitizer suites pass 273/273, fuzz 15/15, CLANG64 257/257,
Android JVM 179/179; MSVC is 28/29 and OpenBSD 267/268. Published CE-088
and RT-107 controls are Validated by CI in their executed lanes.
CW-034 CMake policy/list cleanup, TF-110 OpenBSD buffer/checkpoint correction,
RT-108 SSU2 exception/capacity admission and RT-109 Streaming preparation
ownership are Implemented / static; Pending CI compilation / Pending CI
tests. MSVC prepared selection is 30 targets versus 29 published.
RT-087 initializer attribution, raw-owner callback execution, broader
Streaming allocation seams, device/provider coverage and known lint debt
remain open. Native 10/3/9 groups are not Java differential execution.

Previous compile-blocked snapshot:


Current audit: 5fafdcf1 has two successful workflows and eight compile failures
from CE-088 recurrence (SSU2 disposable timer API). History is 515 runs /
78 SHAs: 162 success, 287 failure, 66 cancelled. Timer ownership correction,
early independent API/mutation checks and RT-107 undelivered receive storage
are Implemented / static; Pending CI compilation / Pending CI tests.
MSVC prepared selection is 29 targets. No native runtime suites, Windows
probe or Android later phases executed after the blocker. RT-087/TF-109
remain pending; exact evidence is retained in `.agents/audits/ci/`.

Previous audit snapshot before the 5fafdcf1 dispatch:


New audit follow-up: RT-105 shared SSU2 socket admission/nonblocking proxy,
RT-106 outbound I2CP checked arithmetic, CE-093 CMake floor compatibility and
CW-033 request-fixture shadowing are Implemented / static; Pending CI
compilation / Pending CI tests. MSVC local selection is 28 targets; published
e1d1b7a6 exercised 25. No newer runs were found in the refreshed history.


Latest retrospective: 505 runs / 77 SHAs (160 success, 279 failure,
66 cancelled). The completed e1d1b7a6 batch has
eight successful workflows and two failures: OpenBSD TF-109 socket-fixture
observation and Windows RT-087 loader initialization. Native Linux matrices,
CLANG64 and all three sanitizer lanes pass the published bounds/lifecycle
controls; this does not validate local changes below.

New work: RT-101 I2CP actual-capacity framing, RT-102 SSU2 proxy authority,
RT-103 deferred child ownership, RT-104 identity-stack cleanup, CE-092 complete OpenSSL probe identity,
SNARK-006 outgoing CANCEL/Fast correlation and atomic block leases, plus SAF
exact-transfer coverage are Implemented / static; Pending CI compilation /
Pending CI tests. TF-109 correction is Implemented / static; Pending CI tests.
Latest I2P stable remains 2.14.1; the current comparison pin is 2.14.1
(`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`), while the earlier 2.14.0 pin
recorded below is historical. Fifteen additional upstream commits are
classified through 988ef86e; the applicable I2CP overflow fix is adapted
locally. Device/provider injection, full endgame,
strict unsolicited Fast-message policy, cgroups and complete core privilege
separation remain open. Exact evidence and historical gaps remain in `.agents/audits/ci/`.

- Local formatting/lint: Implemented / static for C++/Java, Perl/Shell and
  workflows. Perl::Critic's 932 findings and 11 OpenBSD framework ShellCheck
  diagnostics remain Pending. Source-contract/manual CI validation remains
  Pending CI tests; see `.agents/audits/ci/COMPILATION-WARNINGS.md`.

- RT-089: published transcript/message append and alignment controls:
  Validated by CI in executed fdfb1162 lanes; RT-091 factory continuation
  and RT-092 copy controls are Validated by CI in executed b001b969 suites.
- Android VectorPath: Validated by CI Lint at fdfb1162. Pixel/device rendering
  and two ChromeOS ABI findings remain Pending.
- RT-090 / MEM-032: shared storage RPC and metadata deadlines Implemented /
  static; Pending CI compilation / Pending CI tests. Admission/startup/reaping
  bounds and deterministic slow-peer/commit-boundary injection remain Pending.

- RT-086: private scalar cleansing and transactional GOST signing:
  Implemented / static; Pending CI compilation / Pending CI tests.
  Provider/allocation fault injection and wider CRY-236 API remain Pending.

- CONT-050: portable supervisor admission and Asio timer teardown:
  Validated by CI in the executed 9f2934f8 lanes; no clean-matrix claim.
- RT-074 / RT-075 / RT-077: published admission regressions pass at ea333584
  in executed native lanes; broader subscription/dial lifetime work remains.
- TF-101: corrected source-root registration: Validated by CI at ea333584.
- TF-102: failure classification: Validated by CI; Windows startup: CI failure.
- CW-031 / CW-032: complete overrides and bounded BN lengths:
  Validated by CI at 830c65ab in executed lanes.
- RT-078: published metadata source contracts and ordinary lifecycle tests:
  Validated by CI at 830c65ab; allocator fault injection remains Pending.
  Startup root RAII extension: Implemented / static; Pending CI compilation /
  Pending CI tests.
- RT-079 / RT-080: checked decoder and signature constructor geometry:
  Validated by CI at c25a0b08 in executed lanes; no allocator injection.
- RT-081 / RT-082: signing intermediate cleansing and UDP ACK authority:
  Implemented / static; Pending CI compilation / Pending CI tests.
- RT-078: coherent RouterStorage/DataStorage root metadata:
  Implemented / static; Pending CI compilation / Pending CI tests.
- TF-103: runner DNS prevents source docs and service/package checks:
  Blocked; Pending CI tests. No retry/suppression workaround introduced.
- Windows caller-PC capture: Validated by CI at c25a0b08 / 43055686363.
  CLANG64 defaulted-credential cause identified; correction Pending CI tests.
  MSVC worker initialization remains Correction pending.
- CE-088 recurrence: portable ACK timer API and broad source guard:
  Implemented / static; Pending CI compilation / Pending CI tests.
- RT-083 / RT-084 / RT-085: CLI policy/entry, redaction and cancellation:
  Implemented / static; Pending CI compilation / Pending CI tests.
- CONT-051: coherent peer interest across availability, selection and active
  requests: Validated by CI at 9f2934f8. Subsequent HAVE_NONE/BITFIELD
  controls are Implemented / static; Pending CI tests.
- CONT-052: shared Android surrogate-safe presentation bounds:
  Validated by CI (three JVM tests); device validation remains Pending.
- CONT-053: single POSIX stop/startup deadlines and interrupted probes:
  Validated by CI (executed source/child-budget regressions at 80a487d5);
  complete kernel shutdown and detached spawn paths remain Pending.
- CONT-054: upstream torrent direct samples at 2500 ms, unit-safe scheduler
  assertions: Validated by CI in executed 80a487d5 suites.
- CONT-055: idle timer weak ownership, wait identity and bounded expiry:
  Validated by CI in the executed d63b6b90 native suites.
- CONT-056: explicit MSYS Perl, exact GUI image retention and capability
  skip reasons: Validated by CI for those boundaries; deeper MSYS tests
  fail and the GUI fix remains open.
- CONT-057: 127 targeted Javadoc opener corrections and demotion guard:
  Implemented / static; Pending CI tests. Native API coverage remains open.
- CONT-058: schema-scoped shell checker, matching MSYS Git/symlinks,
  POSIX wrappers and physical doc-link containment: Implemented / static;
  Pending CI tests.
- CONT-059: parser/remote diagnostic confidentiality and retained tracker
  owner: Implemented / static; Pending CI compilation / Pending CI tests.

Previous retrospective: 332 retained runs, evidence for 330, on 60 SHAs.
The executed 6390fdea matrix builds past CE-085/086 and validates named
ownership, Tag, tracker and crypto regressions; Debian TF-091 also passes.
RT-063 IPC write admission and TF-093/094 Perl discovery/Windows harvesting
corrections are Implemented / static, Pending CI compilation / Pending CI
tests. Two Android Overdraw corrections await Lint and device validation.
CW-028 Critic debt remains Correction pending: its optional lane skipped.
The optional Android x64/UI lane also skipped, so CE-087 emulator validation
remains pending. Windows Unicode/version/startup, fourteen other Android
Lint findings, platform capability gaps and structural proxy handoff work
remain open; see `.agents/audits/ci/`. No complete clean-matrix claim is made.

Persistent task inventory for the openi2pd fork. IDs are stable. A checked
box does **not** replace the status field: dynamic validation is tracked
separately.

Subagent ownership: Architecture=coordinator; C++23=B; Security=C; IPC/M=coordinator+IPC; I2P=A; Build/DEPS=D; TUI=E; Torrent/RPC=Torrent; Perl=Perl; Tools/FW=F; Docs=G; Android=H; OpenBSD/I; Branding/LEGAL=J/K; CI=J; Tests=C/G/F/Torrent.

Area ID map: `CPP`=B, `SEC`=C, `I2P`=A, `DEPS`/`BUILD`=D, `TUI`=E,
`TOOLS`/`FW`=F, `DOCS`=G, `ANDROID`=H, `OBSD`=I, `BRAND`/`LEGAL`=J/K,
`CI`=J, `TEST`=C/G/Torrent, `PRIVSEP`=M, `TORRENT`=Torrent, `PERL`=Perl,
`I18N`=H/Docs.

Status values: `Pending`, `In progress`, `Blocked`, `Implemented / static`,
`Partially implemented / static`, `Pending CI compilation`, `Pending CI tests`,
`CI failure`, `Correction pending`, `Validated by CI`, `Dropped (reason)`.
Add a parenthetical qualifier only when needed, for example
`Historical evidence (pre-policy)` or `Prepared / not executed`.

Permanent development policy: local compilation, build configuration and test
execution are prohibited for all agents and subagents. Dynamic validation is
CI-only; all build/test/package and maintenance workflows use manual
`workflow_dispatch`, with no pull-request trigger. Every repository change
requires substantive agent/skill synchronization under
`AGENTS.md` “Continuous Agent & Skills Maintenance”. See
`AGENTS.md` “Permanent priority policy: static-only local work”. Historical
local build/test results in this file refer to earlier work and do not validate
current uncommitted changes.

Priority values: `P0` critical, `P1` high, `P2` normal, `P3` low.

Responsible: the coordinator owns integration; each task is executed by the
subsystem owner in the ownership table unless a task says otherwise. The
`Files` field identifies the review boundary.

## A. I2P Java interoperability

Current comparison target: `i2p-2.14.1`, commit
`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` (see `.agents/audits/feature-parity/reference.md`).
The former `i2p-2.14.0` pin (`3c98503c5f14efe7bdd783528ba7f621f12d8081`) is
historical; existing 2.13.0 findings/vectors retain their provenance and do
not establish current-target compatibility. See NET-026 and JAVA-4501.

- [x] **[NET-001]** Record the original I2P Java 2.13.0 comparison checkout (historical).
  - Priority P0; Status Implemented; tag `i2p-2.13.0`, commit `9134f808337b401e8e53c73734c81fab04280c9d`, released 2026-07-24; read-only clone outside the tree (not bundled).
  - Files: external read-only Java reference; `.agents/audits/interoperability/INTEROPERABILITY.md`, `tests/interop/README.md`.
  - Acceptance: tag, commit, version, date recorded; no Java code added to fork.
  - Validation: original 2.13.0 reference only; superseded as comparison target by 2.14.0 on 2026-10-21. No 2.14.0 review is attributed to this task.
- [ ] **[NET-002]** Audit NTCP2 handshake, obfuscation, options, version negotiation and PQ variants against Java.
  - Priority P0; Status Implemented / static; NET-118..NET-123 plus NET-134..NET-140 cover replay, block ordering, termination/control queueing, X/Y/static-key validation, Alice replay, pending-handshake bounds, extra pending bytes, per-version padding and proxy buffer lifetime.
  - Files: `libi2pd/NTCP2.cpp`, `NTCP2.h`; Java `router/transport/ntcp2`; `test-ntcp2-session-confirmed-payload` and `test-ntcp2-handshake-bounds` passed locally.
  - Acceptance: matrix rows with class/function references and any fix.
  - Validation: differential/session/replay/PQ tests pending.
- [ ] **[NET-003]** Audit SSU2 handshake, tokens, relay, peer test, fragmentation, MTU and IPv6 against Java.
  - Priority P0; Status Implemented / static; NET-124..NET-154 cover tokens, headers, PeerTest, PQ/Retry, ACK/NACK, RTO/backoff, multi-fragment SessionConfirmed, MTU, per-family addresses and transport lifecycle.
  - Files: `libi2pd/SSU2*.cpp`, `SSU2Session.h`, `Transports.*`, `RouterInfo.*`, `RouterContext.*`; Java `router/transport/ssu2`; new SSU2 tests passed locally.
  - Acceptance: matrix rows and fixes; OpenBSD live MTU/IPv6 path pending.
- [ ] **[NET-162]** Close the 2026-10-21 SSU2 handshake/ACK/PeerTest/relay integration gaps.
  - Priority P1; Status implemented by static analysis; pending CI compilation and pending CI tests. Fixes: late packet 0 no longer rewinds the receive point/ACK; wrong-type short packets are dropped instead of triggering handshake retransmission; session removal is owner-checked; failed SessionCreated resets Noise state; resend throttle predicate corrected; PeerTest msg 1 source/family/target validation and ±120 s freshness; private/reserved PeerTest/RelayIntro targets rejected; HolePunch per-target/rate admission; late `Established` callbacks posted to the service thread.
  - Files: `libi2pd/SSU2Session.*`, `libi2pd/SSU2.*`, `libi2pd/SSU2OutOfSession.*`, tests `test-ssu2-*`.
  - Validation: prepared reordered/duplicate/loss, wrong-type flood, PeerTest policy and callback-race regressions; no compiler, CTest, TSan/ASan, live relay/PeerTest/MTU/IPv6 run exists.
- [ ] **[NET-163]** Close the 2026-10-21 NTCP2 msg3p2 and termination parity gaps; track remaining options/delayed-close work.
  - Priority P1/P2; Status implemented by static analysis; pending CI compilation and tests. `m3p2len` now uses Java 2.14.0 bounds 459..4048 (send and receive); `REASON_BANNED` marks the peer unreachable. The delayed-close fail state is now implemented (NET-171); the 12-byte options/padding policy, admission cap and establisher-thread socket ownership remain open (NET-172).
  - Files: `libi2pd/NTCP2.*`, `tests/test-ntcp2-*`, `.agents/audits/interoperability/INTEROPERABILITY.md`.
  - Validation: static asserts prepared for 459/4048; no boundary/session/replay/PQ run.

- [ ] **[NET-168]** SSU2 inbound admission and PeerTest resource bounds.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `SSU2_MAX_INBOUND_SESSIONS` (40) is checked before constructing an inbound session; a SessionRequest/TokenRequest at the cap receives a Retry carrying termination reason 19, other types are dropped without inserting the temporary session. PeerTest gain a per-source (v4 /32, v6 /64) fixed-window limit of 12 per 600 s (bounded 256-entry map), a global `SSU2_MAX_PEER_TEST_SESSIONS` (64), Bob rejects with code 3 instead of evicting live state, and Charlie checks `AddSession()` before sending msg 5 (code 66 on failure).
  - Files: `libi2pd/SSU2.{h,cpp}`, `libi2pd/SSU2Session.{h,cpp}`, `tests/test-ssu2-admission.cpp`, `tests/test-ssu2-peertest-policy.cpp`.
  - Residual: the cap covers handshake states only; established-session count remains governed by the existing peer/transport bounds. Capacity selection is not adaptive like Java's.
- [ ] **[NET-169]** SSU2 PeerTest/relay trust boundary.
  - Priority P1 (security); Status Implemented / static; Pending CI compilation; Pending CI tests. HolePunch/Introduced payloads are limited to DateTime, Address, RelayResponse, Padding and Termination (no RouterInfo/NewToken/fragments/relay/PeerTest/ACK). PeerTest msg 5 no longer publishes or updates our external address; msg 7 applies only a corroborated host observation from the Charlie learned in msg 4 (IP and port) after endpoint/port/reserved/blocklist checks, and never publishes a port from one test. The msg 4 to msg 6 target must pass `IsValidPeerTestEndpoint`, server family support and the operator blocklist. Router-hash ban/blocklist checks were added at Charlie msg 2, RelayIntro, Alice msg 4 and Bob's Charlie selection.
  - Files: `libi2pd/SSU2Session.{h,cpp}`, `libi2pd/SSU2.{h,cpp}`, `libi2pd/SSU2OutOfSession.{h,cpp}`, `tests/test-ssu2-holepunch-whitelist.cpp`, `tests/test-ssu2-peertest-policy.cpp`.
  - Residual: no "too close"/own-netblock proximity check for msg 6; a mapped NAT port can no longer be published from a single peer test (Java also requires corroboration).
- [ ] **[NET-170]** SSU2 conformance and memory hardening.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. `Established()` in `SessionConfirmedSent` requires an ACK covering packet 0 (`acnt == ackThrough`); handshake clock skew is 120 s with an RTT/2 allowance; PeerTest/HolePunch accept `ver` 2..4 while still sending 2; the RouterInfo block requires the single-fragment byte `0x01`; a version-rejection Retry with token 0 now requests a fresh token instead of failing (PQ fallback no longer dead-ends); `m_Address` is mutex-guarded for the cross-thread transports read; out-of-sequence fragments charge the fixed slab with a dedicated 128 KiB budget and the per-session incomplete-message cap is 32; relay tags are non-zero, first-wins and expire (10 s Bob / 30 s Alice) with an explicit role; `Testing` is set only after the msg 4 signature verifies and cleared on every exit; the introducer predicate rejects tagless/expired entries and selects by session family; published/effective IPv6 MTU is capped at 1488.
  - Files: `libi2pd/SSU2Session.{h,cpp}`, `libi2pd/SSU2.{h,cpp}`, `libi2pd/SSU2OutOfSession.*`, `libi2pd/RouterContext.cpp`, `tests/test-ssu2-control-plane.cpp`, `tests/test-ssu2-session-fragment-bounds.cpp`, `tests/test-ssu2-peertest-policy.cpp`.
  - Residual: `ProcessData` still establishes Alice on any authenticable data packet (deliberate); incomplete-message expiry is observed at the 72 s cleanup pass despite the 10 s timeout; pool shared-state lifetime and endpoint snapshots are fixed by AUDIT-DEC24-03, while remaining SSU2 socket-sharing/address publication work tracks SEC-025.
- [ ] **[NET-171]** NTCP2 AEAD-failure, padding, skew and netID hardening.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. SessionCreated padding limits are corrected to the ntcp2-hybrid table (v4 1168, v5 1648) with a 3296-byte buffer equality check. A data-phase AEAD failure now enters a bounded drain (18..1041 bytes, 10 s, fixed buffer) and only then sends reason 4; a stalled frame sends reason 14 after 30 s. Clock skew sends SessionCreated normally and terminates with reason 7 after SessionConfirmed; a msg1 netID mismatch bans the source; a signed foreign `netId` is exposed via `RouterInfo::HasForeignNetId()` and answered with reason 17 + unreachable + ban. The RouterInfo request-flood flag is honoured for blocks under 3 KiB; malformed DateTime/Termination block sizes are fatal.
  - Files: `libi2pd/NTCP2.{h,cpp}`, `libi2pd/RouterInfo.{h,cpp}`, `tests/test-ntcp2-handshake-bounds.cpp`, `tests/test-ntcp2-failstate.cpp`, `tests/test-ntcp2-netid-signal.cpp`.
  - Residual: a partial 2-byte length now has a 30 s deadline and handshake snapshots/ownership are generation-fenced (AUDIT-DEC24-04); the blocking `available()` body fast path is removed. NTCP2 inbound admission cap, 12-byte options negotiation and full establisher-thread socket I/O remain open (NET-172). New async-only body behavior awaits CI.
- [ ] **[NET-172]** NTCP2 admission, options and cross-thread socket ownership.
  - Priority P1/P2; Status Partially implemented / static; Pending CI compilation; Pending CI tests. NTCP2 bodies and both tunnel input paths now always use asynchronous reads; an empty Streaming send initiates the tunnel SYN without waiting for local bytes. AUDIT-DEC24-04 adds a bounded partial-length deadline and generation-fenced shared handshake snapshots. Remaining: no established-session cap and a 512-slot pending map keyed per exact IP (an IPv6 /64 can hold all slots) with a 28-33 s sweep for a 10 s timeout; full establisher-thread socket IO ownership; padding Options negotiation. Planned: per-prefix pending keying and failure ban, session cap, strand/post socket ownership, and a 12-byte options value type.
  - Reference: spec/ntcp2 SessionRequest/Options; Java `InboundEstablishState`, `NTCPConnection`, `NTCP2Options`.
- [ ] **[NET-004]** Audit I2NP message types, serialization, timestamps and malformed handling.
  - Priority P1; Status Statically reviewed; bounds fixes in NET-015/I2P-002; dynamic pending.
- [ ] **[NET-005]** Audit RouterInfo/LeaseSet/LeaseSet2/EncryptedLeaseSet parsing and validation.
  - Priority P1; Status Implemented / static; LS-109..LS-125, RI-005..RI-016 and DB-109..DB-125 cover LeaseSet/RouterInfo parsing, freshness, ownership, replacement and persistence; dynamic vectors pending.
- [ ] **[NET-006]** Audit netDb/floodfill lookup, store, expiration and reseed behavior.
  - Priority P1; Status Implemented / static; DB-104..DB-125 cover netDb replacement, DLM/DSRM, clove origin, lookup/flood throttling, lifecycle, persistence and lookup bounds; dynamic floodfill/lookup pending.
- [ ] **[NET-007]** Audit tunnel build records, garlic routing and delivery semantics.
  - Priority P1; Status Statically reviewed; tunnel time fix I2P-004; dynamic tunnel test pending.
- [ ] **[NET-008]** Audit Streaming, Datagram2/3, SAM and I2CP wire behavior used by Java clients.
  - Priority P1; Status Statically reviewed; client fixes I2P-006..009; dynamic client matrix pending.
- [ ] **[NET-009]** Audit ECIES-X25519-AEAD-Ratchet, signatures, key derivation and nonces.
  - Priority P0; Status Statically reviewed; ratchet fixes I2P-009/I2P-010 and NET-015; crypto vectors pending.
- [x] **[NET-010]** Produce `.agents/audits/interoperability/INTEROPERABILITY.md` with Java class/function references.
  - Priority P0; Status Implemented / dynamic validation pending; covers all major areas, not every sub-message.
- [ ] **[NET-011]** Implement justified fixes for confirmed incompatibilities.
  - Priority P0; Status Implemented / static for I2P-001..012; I2P-013 remains blocked; all dynamic Java/C++ validation pending.
- [x] **[NET-013]** Fix RouterInfo size cap to 4096 to match Java `MAX_UNCOMPRESSED_SIZE`.
  - Priority P0; Status Implemented / dynamic validation pending; `RouterInfo.h` comment references Java 2.13.0.
- [ ] **[NET-012]** Prepare differential tests and controlled Java/C++ integration harness.
  - Priority P1; Status Harness expanded / no dynamic test executed; `tests/interop/`; never touch public I2P network.
- [ ] **[NET-014]** Fix `NetDb::SaveUpdated()` iterating `m_RouterInfos` without the mutex; design snapshot/object locking.
  - Priority P0; Status Implemented / static; snapshots `m_RouterInfos` under `m_RouterInfosMutex`; TSan/live persistence pending.
- [ ] **[NET-015]** Apply Java 2.13.0 transport/ratchet/LeaseSet/netDb/client static-interoperability corrections.
  - Priority P0/P1; Status Implemented / static; previous audit baseline; dynamic Java/C++ validation, ASan/TSan, fuzz and OpenBSD/LibreSSL builds pending.
- [ ] **[NET-016]** Apply the Java 2.13.0 NTCP2 replay, SessionConfirmed ordering/size, data-phase ordering and termination-count corrections.
  - Priority P1; Status Implemented / static; NET-118..NET-123 and NET-134..NET-140; `test-ntcp2-session-confirmed-payload` and `test-ntcp2-handshake-bounds` passed in the local 42-test CTest run; no live replay/handshake execution.
- [ ] **[NET-017]** Apply the Java 2.13.0 SSU2 token, header-validation, PeerTest, PQ/version, MTU and fragment-ordering corrections.
  - Priority P1; Status Implemented / static; NET-124..NET-154; all SSU2/control regression tests passed in the local 42-test CTest; no live SSU2 relay/PeerTest/MTU matrix.
- [ ] **[NET-018]** Apply the Java 2.13.0 Streaming, Datagram2/3, SAM and I2CP client corrections.
  - Priority P1; Status Implemented / static; SAM-105..SAM-109, DG-102/DG-104, STR-101..STR-103 and I2CP-103/I2CP-104; `test-datagram-options`, `test-sam-datagram-framing` and `test-streaming-buffer` passed locally; dynamic SAM/I2CP/stream tests pending.
- [ ] **[NET-019]** Apply the Java 2.13.0 LeaseSet/netDb/DatabaseStore/tunnel-build corrections.
  - Priority P1; Status Implemented / static; LS-104..LS-108, DB-101..DB-103 and TU-101; `test-leaseset-netdb-2.13-freshness` passed locally; dynamic netDb/tunnel validation pending.
- [ ] **[NET-020]** Apply the Java 2.13.0 crypto/ratchet/Garlic validation corrections.
  - Priority P1; Status Implemented / static; CRY-201, RT-201/RT-202, GAR-201, B33-201, ID-201 and SIG-201; `test-crypto-wire-validation` passed locally; live NS/NSR/Garlic and LibreSSL gates pending.
- [ ] **[NET-021]** Apply the Java 2.13.0 LeaseSet/RouterInfo/netDb validation, freshness, ownership and replacement corrections.
  - Priority P1; Status Implemented by static analysis; LS-109..LS-118, RI-005..RI-016 and DB-104..DB-112; tests prepared but current tree is pending CI compilation/tests; live Java floodfill/handshake tests pending.
- [ ] **[NET-022]** Align cross-type LeaseSet1/LeaseSet2 replacement with Java `isNewer()`.
  - Priority P1; Status Implemented by static analysis; `LeaseSet::GetEarliestLeaseDate` and `NetDb::IsLeaseSetNewer` now compare earliest leases whenever either entry is LS1; LS2/LS2 uses published; encrypted outer layers use zero, and Meta now records its earliest entry. `test-leaseset2-java213-regression` checks Meta earliest; pending CI.
- [ ] **[NET-023]** Apply the 2026-10-19 third static pass against Java 2.13.0 (latest stable).
  - Priority P1; Status Implemented / static, CI pending; NET-155..NET-161, LS-119..LS-121, DB-113/DB-114, RS-101, SAM-110, DG-105, STR-104 and CRY-202..CRY-203 corrected. PARITY-002..PARITY-004 subsequently added SSU2 path/flood retransmission, runtime ML-KEM probing, RSA verification and SAM persistent framing; residual SAM quoted/routing edge cases, per-session datagram version and I2CP TYPE_KEY/secret association remain. No Java peer, differential run or sanitizer execution.
- [ ] **[I2P-001]** Implement MetaLeaseSet (DatabaseStore type 7) parsing, signature/identity/lease validation, storage, lookup and malformed-input handling.
  - Priority P1; Status Implemented / static; LS-115 Meta parsing, 16-entry/earliest bounds, netDb store/serve and Java-canonical header/revocation rejection (I2P-014); dynamic Java vector pending. `LeaseSet.*`, `NetDb.cpp`; `test-leaseset2-java213-regression` fixture rebuilt Java-canonically.
- [ ] **[NET-024]** Apply the 2026-10-19 crypto/ratchet/PQ static audit.
  - Priority P0/P1; Status Implemented / static, CI pending; CRY-206..CRY-214: NSR/ES payloads are pre-validated before side effects, NS uses a deliberate stricter non-empty Garlic policy (Java accepts an empty clove set), NS replay cache is 5-minute/4096-entry, tag index 65535 is accepted, tag-budget checks precede chain advancement and evict expired entries, LibreSSL/no-PQ publication and selection are gated, unsupported hybrid keys are not advertised, Ed25519ph now uses Java-compatible plain Ed25519, and RedDSA keys are wiped. PARITY-002 added the runtime ML-KEM provider probe. Residual: type-5/type-7 NSR vectors, 7/4 multi-key session matrix, Java-generated NS/NSR vectors and ASan/TSan/CI execution. No dynamic validation.
- [ ] **[NET-164]** Apply the 2026-10-21 Ratchet/ECIES/AEAD/signature/Elligator2/PQ crypto audit.
  - Priority P0/P1; Status implemented by static analysis; pending CI compilation and pending CI tests. CRY-215..CRY-225: CSPRNG-derived RNG seeds and fail-closed peer ordering; AEAD multi-buffer failure aborts the NTCP2 write before sequence advance; ratchet/AES/NTCP2 key zeroization; ratchet tag boundary 0..65535 plus expired-tag eviction and one forward/one reverse NEXT_KEY per payload; automatic NSR/ACK fallback timer for every ClientDestination; LS2 rejects RSA offline transient keys while Datagram2/Streaming retain Java policy; Ed25519 blinding validates the decoded point; GOST applies RFC 7091 e=1-if-zero with scalar cleansing; SSU2 resets KEM state on version fallback and consumes IncompatibleVersion Retry; explicit `i2cp.leaseSetEncType` fails closed when unsupported; I2CP LeaseSet2 private-key lengths are validated.
  - Files: `libi2pd/util.cpp`, `IdentMetrics.*`, `Tag.h`, `Crypto.*`, `Ed25519.*`, `Blinding.cpp`, `Gost.cpp`, `Signature.h`, `LeaseSet.*`, `Datagram.cpp`, `Streaming.cpp`, `Destination.*`, `Garlic.*`, `ECIESX25519AEADRatchetSession.*`, `NTCP2.*`, `SSU2Session.cpp`, `libi2pd_client/I2CP.*`; tests `test-rng-seed`, `test-aeadchacha20poly1305`, `test-gost-sig`, `test-eciesx25519-ratchet-tagsets`, `test-ntcp2-*`.
  - Validation: prepared differential/negative vectors; no compiler, CTest, ASan/TSan, provider matrix, Java peer, OpenSSL/LibreSSL, live ratchet or workflow run exists. The NSR timer is implemented; its lifecycle test, the deliberate NS empty-clove policy and ML-KEM NS/NSR transcript vectors remain pending.

- [ ] **[NET-165]** Apply the 2026-10-21 RouterInfo/DatabaseLookup/SearchReply/floodfill/LeaseSet netDb audit.
  - Priority P0/P1; Status implemented by static analysis; pending CI compilation and pending CI tests. DB-115..DB-125 and LS-122..LS-125: clove-delivered I2NP keeps its untrusted origin and cannot bypass direct-only DLM/DSM policy; client LeaseSet DSRMs are bound to queried peers, deduplicated and capped at 16 followed hashes; per-(sender,tunnel) lookup and per-key flood throttles are bounded; fresh zero-address RouterInfos are stored but not selectable; RouterInfo persistence takes one atomic updated snapshot, installs the buffer before publishing the flag, and replaces files via a temporary rename; reseed preserves the local RouterInfo/floodfill entry and is fenced by Stop; Start uses locked counts; encrypted LS2 rejects RSA blinded signature types; LS2 PopulateLeases is a no-op; Meta lifetime is bounded by the latest entry; LS1 buffers are trimmed to the signed body.
  - Files: `libi2pd/I2NPProtocol.*`, `RouterContext.cpp`, `RouterInfo.*`, `NetDb.*`, `NetDbRequests.*`, `Destination.*`, `LeaseSet.*`, `Reseed.cpp`; tests `test-tunnel-dsm-policy`, `test-leaseset2-java213-regression`, `test-netdb-*`.
  - Validation: prepared malformed/replay/throttle/canonical-buffer regressions; no compiler, CTest, ASan/TSan, live floodfill/Java peer or workflow run. Reply-key 0x12 remains intentionally fail-closed because Java 2.14 still has no normative sender/KDF.

- [ ] **[NET-166]** Apply the 2026-10-21 tunnel-build/I2NP/Garlic routing audit.
  - Priority P0/P1; Status implemented by static analysis; pending CI compilation and pending CI tests. TU-102..TU-106: reject duplicate peers in a path, reject zero receive/next tunnel IDs, publish the replacement zero-hop outbound tunnel, choose zero-hop from the selected path (not base length), advance the shared RNG for record shuffles and accept varied lengths for pre-expiry recreation. I2NP-006..I2NP-010: reject LOCAL delivery at an OBEP, whitelist clove-delivered types, reserve the gateway header and fail oversized wrappers, validate the inner I2NP expiration and add bounded per-tunnel IV replay plus reassembly tables. GAR-001..GAR-004: bound local clove lengths, enforce clove freshness, make encryption fallible and null-check router sessions. CONC-006/CONC-007: owner-bind and unregister custom selectors and synchronize explicit/trusted peer configuration.
  - Files: `libi2pd/Tunnel.*`, `TunnelBase.h`, `TunnelPool.*`, `TunnelEndpoint.*`, `TransitTunnel.cpp`, `I2NPProtocol.*`, `RouterContext.cpp`, `Garlic.*`, `TunnelGateway.*`, `CryptoKey.*`, `Identity.h`, `RouterInfo.*`, `LeaseSet.*`, `libi2pd_client/MatchedDestination.*`; tests `test-tunnelpool-zero-hop`, `test-tunnel-dsm-policy`, `test-protocol-bounds`, `test-eciesx25519-ratchet-session`.
  - Validation: prepared peer-uniqueness, zero-ID, clove-origin/expiry, gateway-boundary/expiry, IV replay, selector-lifetime and peer-config race regressions; no compiler, CTest, ASan/TSan, fuzzer, live tunnel or workflow run. No privilege-separation boundary carries tunnel keys; that invariant remains unchanged.

- [ ] **[PARITY-015]** Apply the 2026-10-21 user-services (HTTP/SOCKS/reseed/address-book) audit.
  - Priority P1/P2; Status implemented by static analysis; pending CI compilation/tests. HTTP-101: case-insensitive `.i2p`/`.i2p.alt` classification and blocking of loopback/private clearnet outproxy targets. SOCKS-101: case-insensitive/underflow-safe `.i2p` classification, IP-literal conversion and port-0/private target rejection. RS-102..RS-106: TLS chain/hostname verification, bounded SU3/ZIP/HTTP sizes and entry counts, and network-bundle freshness. AB-101..AB-105: `.i2p.alt` lookup alias, `www.` fallback, 5 MiB subscription/entry caps, and tombstone enforcement on lookup/jump inserts. TUI/Android per-tunnel inventory/replace action remains open.
  - Files: `libi2pd_client/HTTPProxy.*`, `SOCKS.cpp`, `AddressBook.*`, `libi2pd/Reseed.*`, `Config.cpp`, `.agents/audits/feature-parity/FEATURE-PARITY.md`, docs.
  - Validation: prepared classifier, subscription bound, reseed cap/freshness and b32/b33 regressions; no compiler, CTest, sanitizer, fuzzer, Java peer, live proxy/reseed or device run. No commit/push.

- [ ] **[NET-167]** Apply the 2026-10-21 SAM/I2CP/Streaming/Datagram audit.
  - Priority P1/P2; Status implemented by static analysis; pending CI compilation/tests. SAM-117..SAM-121: per-port acceptor teardown/queue removal, closed-socket accept guard, PORT/duplicate subsession validation, SESSION STATUS on create errors, whitespace-normalised HELLO and balanced session shutdown. I2CP-109..I2CP-111: b33 HostReply checks the blinded store key, one terminal MessageStatus per nonce, and CreateLeaseSet2 stages/validates keys before installing. STR-108..STR-112: bounded saved packet tables, locked stream lookup, port-preserving ping/pong, SYN authentication/open-stream acceptance and terminated-send guard. DG-108..DG-110: unauthenticated Datagram3 cannot create/ack a session, wildcard receiver replacement and Datagram1/2 identity refresh.
  - Files: `libi2pd_client/SAM.*`, `libi2pd_client/I2CP.cpp`, `libi2pd/Streaming.*`, `libi2pd/Destination.*`, `libi2pd/Datagram.*`, `libi2pd/LeaseSet.*`; tests `test-sam-*`, `test-i2cp-*`, `test-streaming-*`, `test-datagram-*`.
  - Validation: prepared parser/async/replay/port regressions; no compiler, CTest, ASan/TSan, fuzzer, Java peer, SAM/I2CP client or workflow run. I2CP multi-key map publication remains a TSan residual (CONC-008). No commit or push.

- [ ] **[NET-025]** Apply the 2026-10-19 client-protocol static pass.
  - Priority P1; Status Implemented / static, CI pending; SAM-112..SAM-116 (large frames, SILENT connect, LISTEN_PORT accept, no 3 s expiry, signature types), I2CP-106..I2CP-108 (direct b33 association, HostReply LS2 options, TYPE_KEY merge), DG-106/DG-107 (session-table null guard, no inbound version mutation, hash-only DG3) and STR-105..STR-107 (async incoming LeaseSet, SYN MTU, offline/close authentication). Residual: SAM tokenizer/pipelining, secret-blinded I2CP, per-session datagram version, Datagram3/Streaming vectors and all dynamic validation. SAM 3.3 `LISTEN_PROTOCOL` and protocol-aware RAW dispatch/receiver reset are implemented statically (`test-sam-subsessions`).
- [ ] **[I2P-002]** Implement DatabaseLookup reply-key flags `0x12` (ECIES ratchet public key without tag) with correct encrypted replies and no cleartext fallback.
  - Priority P1; Status Implemented / static; DB-104/DB-105 strict 0x02/0x10 parsing and 0x12 fail-closed. Java 2.14.0 parses 0x12 into an unused key, replies cleartext (its wrapper supports only 0x02/0x10) and has no sender/KDF; the spec form is TBD, so no KDF is invented. `NetDb.cpp`, `test-netdb-store-lookup-hardening` matrix prepared.
- [ ] **[I2P-003]** Validate DatabaseSearchReply sender/from hash and pending-request association; reject truncated/fabricated replies.
  - Priority P1; Status Implemented / static; DB-106..DB-108 strict DSRM parser, mandatory trailing from, one reply per queried peer and 4096 pending-request cap; `test-netdb-dsrm-correlation`/`test-netdb-lookup-wire-bounds` passed locally.
- [ ] **[I2P-004]** Add short/long tunnel-build request time windows, stale/future/replay handling and correct rejection codes.
  - Priority P1; Status Implemented / static; `TransitTunnel.cpp`; 8-minute age/5-minute future drop semantics and code-30 layer-encryption rejection; duplicate-build Bloom filter and dynamic clock-skew tests pending.
- [ ] **[I2P-005]** Apply Java one-hour RouterInfo freshness to floodfill lookups without affecting LeaseSet/local responses.
  - Priority P1; Status Implemented / static; one-hour RouterInfo freshness plus clock fudge, hidden/self exclusion, DB-112 persistence bounds and the 54-minute `U`-cap/introducer plus 75-minute SSU-only predicates (NET-176); live aged-RI lookup pending. `NetDb.cpp`, `test-netdb-store-lookup-hardening`.
- [ ] **[I2P-006]** Complete SAM 3.2 STREAM ACCEPT/RAW RECEIVED port/protocol fields, version gating, defaults, errors and close behavior.
  - Priority P2; Status Implemented / static; SAM 3.2 port/protocol defaults, STREAM CONNECT/ACCEPT, DATAGRAM/RAW framing, version gating and connect wait; 3.0/3.1/3.2 matrix pending. `SAM.cpp/.h`; SAM 3.0/3.1/3.2 matrix pending.
- [ ] **[I2P-007]** Implement I2CP BlindingInfo type 42 parsing/association and b33/encrypted destination resolution.
  - Priority P1; Status Implemented / static; type-42 parser, bounded cache and derived-b33 association; secret-blinded and TYPE_KEY association limitations remain. `I2CP.cpp/.h`; Java client vectors pending.
- [ ] **[I2P-008]** Handle Datagram3 first contact without cached LeaseSet using authenticated ratchet identity and bounded pending lookups.
  - Priority P2; Status Implemented / static; bounded HashReceiver and session table, first-contact Datagram3 delivery; no-cache/concurrency tests pending. `Datagram.cpp/.h`; no-cache/latency tests pending.
- [ ] **[I2P-009]** Implement Datagram2 offline signature emission/verification with delegation, expiry and malformed cases.
  - Priority P2; Status Implemented / static; Datagram2 offline section sign/verify, expiry/delegation checks; Java offline-key vectors pending. `Datagram.cpp/.h`; offline-key vectors pending.
- [ ] **[I2P-010]** Iterate all locally supported PQ encryption types for incoming Ratchet New Session messages with safe fallback.
  - Priority P1; Status Implemented / static; bounded local PQ candidate iteration, per-candidate trial state, replay/DateTime preserved; PQ type matrix pending. `ECIESX25519AEADRatchetSession.*`; PQ type matrix pending.
- [ ] **[I2P-011]** Validate SSU2 RelayRequest signature, timestamp, version, fields, state, replay and resource limits; align RelayResponse/HolePunch validation.
  - Priority P0/P1; Status Implemented / static; RelayRequest/Response/Intro timestamp, version, length, signature, replay and resource checks; HolePunch version fixed to 2 and PeerTest source validation added; forged/replayed relay and live PeerTest tests pending. `SSU2Session.cpp`, `SSU2OutOfSession.cpp`; forged/replayed relay tests pending.
- [ ] **[I2P-012]** Audit and align NTCP2/SSU2 protocol-significant timeouts, resends, idle/close and recovery without blindly copying Java constants.
  - Priority P2; Status Implemented / static; SSU2 25 s establish with 1.25/2.5/5/10 s handshake backoff and RFC 6298 data RTO/backoff; NTCP2 10 s establish/120 s idle and completion-driven termination; lossy/latency and restart tests pending. `NTCP2.*`, `SSU2*`; lossy/latency matrix pending.
- [ ] **[I2P-013]** Investigate GOST signature types 9/10; implement only if a real, safe dependency exists; otherwise document the block and never advertise support.
  - Priority P3; Status Blocked - dependency/protocol evidence; `Identity.h`, crypto backend; no implementation until provable.
- [ ] **[TEST-017]** Execute the Java 2.13.0 differential matrix: serialization, malformed inputs, handshakes, netDb, tunnels, ratchet, Datagram and client protocols.
  - Priority P0; Status Harness expanded / static; 26 checked-in cases reviewed (24 static/vector OK, 2 documented known gaps: I2NP checksum and proposal-154 0x12), `interop-static` is registered in CTest and the manual CI interop job validates the pinned reference. No differential C++ binary, live Java peer or public-network test has executed.
- [ ] **[TEST-018]** Add fuzz/regression cases for every new parser and time/expiry check (MetaLS, DLM 0x12, DSRM, tunnel time, relay, PQ iteration, offline D2).
  - Priority P0; Status Partially implemented; `test-su3-bounds` added; remaining parser/time fuzz and malformed fixtures pending.
- [ ] **[TEST-021]** Re-run the registered CTest suite in manual CI on the current revision.
  - Priority P0; Status Pending CI tests; historical evidence (pre-policy): Linux/GCC 16.2.0/OpenSSL 4.0.3 CTest **48/48** passed at that time, but this does not validate the current uncommitted tree. No Java peer, sanitizer, fuzzer, OpenBSD/LibreSSL, Windows or Android execution.
- [ ] **[TEST-022]** Integrate all subsystem tests into CMake/CTest and the manual GitHub Actions matrix.
  - Priority P0; Status Implemented / static; every applicable `test-*.cpp` is registered, `interop-static`, `perl-doc-links`, `android-config-static` and `android-locale-policy` are CTest targets, and suite labels group i2p/security/memory/IPC/TUI/torrent/tools/Perl/interop/platform/Android. Linux-only sandbox/IPC tests are now registered only on Linux, and OpenBSD policy/imsg tests only on OpenBSD. Linux Clang/GCC, full Windows MSYS2 CTest, OpenBSD, Android unit/Lint/APK, ASan+UBSan, TSan and fuzz smoke jobs are prepared. No current workflow run includes these uncommitted changes; compilation/tests pending CI.
- [ ] **[SEC-014]** Review malformed RouterInfo address/property parameter parsing and SSU2 address-family mismatch.
  - Priority P1; Status Implemented / static; RouterInfo option bounds/duplicates/introducer indices and SSU2 cross-family Address handling fixed; malformed corpus pending.
- [ ] **[OPENBSD-SBX-1]** Fix OpenBSD reseed URL canonicalization in `Daemon.cpp`; `AbsolutePath()` currently prefixes non-absolute URLs.
  - Priority P0; Status Implemented / dynamic validation pending; URL is left untouched and the unveil setup skips it.
- [ ] **[OPENBSD-SBX-2]** Register/implement `unix.handle_sigtstp` on OpenBSD or remove the dead TSTP/CONT path.
  - Priority P1; Status Implemented / static; option is now registered for OpenBSD; dynamic signal test pending.
- [ ] **[OPENBSD-SBX-3]** Decide whether a custom `openbsd.pledge_file` may bypass the fixed startup pledge; document or enforce.
  - Priority P1; Status Implemented / static; the file is now a **subset selector**, not additive: one bounded parser serves both phases, comments/blank lines are rejected, every token must already be in the phase base set, duplicates are ignored, and the runtime phase rejects `proc exec id chown dpath prot_exec pf bpf vmm tty audio video tape disklabel drm wroute settime`. Startup fails when the runtime set is not a strict subset of the startup set. Dynamic OpenBSD test pending.
- [ ] **[OPENBSD-SBX-4]** Add native OpenBSD per-role policies, startup-time worker spawning and capability checks.
  - Priority P0; Status Implemented / static, CI pending; `OpenBSDSandbox` builds supervisor/log/storage/network/crypto/admin policies, the supervisor/log pair is spawned before the runtime pledge, workers refuse euid 0, and `test-privsep-openbsd-policy` forks negative storage/network capability cases. No OpenBSD compile/runtime result.
- [ ] **[OPENBSD-SBX-5]** Migrate storage, network, crypto and admin backends under the OpenBSD policies and add typed imsg/SCM_RIGHTS operations.
  - Priority P0; Status In progress / static; storage uses a pre-pledge broker, inherited root fd4 and supervised workers; network/crypto/admin and the core network boundary remain pending.
- [ ] **[OPENBSD-SBX-6]** Complete supervised OpenBSD storage startup without post-pledge path walks.
  - Priority P0; Status Implemented / static, CI pending; the broker no longer uses `openat()` after pledge or needs `rpath`. It passes its immutable root at fd4; the worker walks the relative path, verifies dev/inode/ownership and the configured pathname before applying pledge/unveil. Forwarded workers are disowned after channel handoff, brokers return typed per-request errors, and launches use a replenished one-minute window. No OpenBSD runtime result.
- [ ] **[OPENBSD-SBX-7]** Tighten storage and imsg capability policies.
  - Priority P0; Status Implemented / static, CI pending; Storage requires a non-empty absolute unveil root and drops unused `fattr`/`flock`; `ImsgChannel::AdoptValidated` checks socket type, CLOEXEC and `getpeereid` before fdpass, failed sends poison the channel, and descriptor ownership matches `Channel`. Tests prepared; no OpenBSD runtime result.
- [ ] **[OPENBSD-PID-1]** Implement a readiness check for the daemonized rc.d start; `--daemon` currently exits before pidfile/pledge/transport readiness.
  - Priority P1; Status Implemented / static; daemon parent waits up to 60 s for a close-on-exec readiness byte after pidfile/sandbox/logger/start; timeout kills the child. Dynamic rc.d test pending.
- [ ] **[OPENBSD-LOG-1]** Synchronize `Log::Reopen()` with the logger thread for SIGUSR1 rotation.
  - Priority P1; Status Implemented / static; logger destination/stream replacement and writes are synchronized; rotation stress procedure documented. Dynamic SIGUSR1 test pending.
- [ ] **[OPENBSD-VAL-1]** Execute `docs/security/openbsd-validation.md` on a real OpenBSD host (pledge/unveil, pidfile, signals, SSU2/MTU, worker role policies, imsg/SCM_RIGHTS).
  - Priority P0; Status Pending; dynamic validation required, including `test-privsep-openbsd-policy`, `test-privsep-openbsd-imsg`, supervised storage path replacement, broker-survives-rejection and worker-survives-broker-exit cases.

## B. C++23 modernization

- [x] **[CPP-001]** Require C++23 in CMake; remove C++20 fallback and obsolete preprocessor branches.
  - Status Implemented / static; CMake contract and source inspection only. Historical GCC 16 evidence predates the static-only policy and does not validate the current tree.
- [ ] **[CPP-002]** Audit remaining raw owning pointers and manual `new[]`/`delete[]`.
  - Priority P1; Status Partially implemented / static; Streaming/Gzip, LeaseSet/Identity, NTCP2/Transports, client temp buffers, TorrentsDHT, daemon pimpl and library thread owners converted. CPP-013 additionally converts `Piece::m_Data`, `UDPTunnel`'s resolver thread and `TunnelConfig`'s hop chain. Remaining raw owners are the Streaming packet pool and the ElGamal precomputation table; no compile/sanitizer run.
- [ ] **[CPP-003]** Replace remaining avoidable C-style buffers and macros in hot paths.
  - Priority P2; Status Partially implemented / static; Gzip stack buffers, Streaming span APIs, Base64 span output and tool chunk spans added; remaining packet/crypto C buffers intentionally deferred for performance review.
- [ ] **[CPP-004]** Convert tunnel/router status reads used by TUI to safe snapshots/atomics.
  - Priority P1; Status Implemented / static; TUI-visible RouterContext/tunnel creation fields are atomic and TuiServerCommon uses accessors only; TSan matrix pending.
- [ ] **[CPP-005]** Add `std::expected`/`optional` to recoverable configuration/filesystem APIs where safe.
  - Priority P2; Status Partially adopted / static; `expected` is used by TUI/tools, `optional` by tools and `ByteStreamToBase64(std::span)` is available; filesystem/configuration APIs remain a separate compatibility pass.
- [ ] **[CPP-006]** Consider namespace/enum cleanup and strongly typed protocol constants without ABI breaks.
- [ ] **[CPP-007]** Maintain the clang-format profile and format C/C++ sources consistently; verify build after the formatting pass.
  - Priority P1; Status Implemented / static formatting; 245 C/C++ and Java files formatted; compile/CI validation pending.
- [x] **[CPP-008]** Remove obsolete dependency-compatibility branches and enforce justified minimum library versions.
  - Priority P1; Status Implemented / static, CI pending. Floors are now OpenSSL 3.0.2 / LibreSSL 4.0 / zlib 1.2.11, Boost 1.74 core / 1.81 JSON+URL, and MiniUPnPc 2.2.6/API 17. Removed the OpenSSL 3.0.0 SipHash exception, pre-LibreSSL-4.0 in-place AEAD copy, MiniUPnPc API<14/10/8 branches (keeping the API 18 `UPNP_GetValidIGD` signature capability and rejecting API<17), Windows XP `inet_pton_xp`/`inet_ntop_xp` and `WINVER == 0x0501`, MSVC `sprintf_s` branches, Android non-Clang/API<24 polyfills, the legacy LLVM atomic probe, `EVP_MD_CTX_create`/`destroy` aliases, `OPENSSL_SUPPRESS_DEPRECATED`, and the `JSON_SUPPORTED`/old-Boost and `BOOST_ASIO_HAS_STD_ARRAY`/Bind placeholder fallbacks. `I2PEndian` now uses C++23 `std::endian`/`std::byteswap` on Windows and the platform `endian(3)` header on Unix, and redundant Boost.Atomic/Filesystem/JSON/URL packages were removed from CI, Debian, Docker and Android vcpkg where unused; MiniUPnPc remains in the Android vcpkg manifest because UPnP is enabled by default. OpenBSD libc++ `<expected>`/`move_only_function`/`clock_cast` fallbacks remain explicitly documented. No build or dependency-matrix execution.
- [ ] **[CPP-009]** Convert remaining library ownership trees, tag buffers, temporary arrays and OpenSSL handles to RAII.
  - Priority P1; Status Implemented / static; Kademlia `DHTNode`/root use `std::unique_ptr`, Garlic `UnconfirmedTags`/payload buffer, Reseed compressed buffers, Signature ED25519/EVP contexts and GOST curve/temporary `BIGNUM` owners are scoped; `test-kad-dht`, `test-signature-identity-hardening` and extended `test-reseed-zip-bounds` prepared; compile/ASan/TSan pending.
- [ ] **[CPP-010]** Convert daemon descriptor, `FILE*` and OpenSSL ownership to scoped RAII.
  - Priority P1; Status Implemented / static; readiness pipe/pidfile guard and I2PControl certificate/key objects use local owners with checked OpenSSL/PEM returns; Linux/OpenBSD runtime and sanitizer pending.
- [ ] **[CPP-011]** Modernize tool/client lifetime and span/expected boundaries without changing CLIs or wire formats.
  - Priority P2; Status Implemented / static; ClientContext/AddressBook use `unique_ptr`, client key buffers use vectors, x25519/i2pbase64/Base use span/RAII, and `test-addressbook` is prepared; CI pending.
- [ ] **[CPP-012]** Add OpenSSL 4.0.x provider/TLS compatibility without breaking OpenSSL 3.x or LibreSSL.
  - Priority P0; Status Implemented / static; pending CI compilation/tests. CMake reads the selected `opensslv.h`, enforces OpenSSL 3.0.2+/LibreSSL 4.0+, exposes `I2PD_OPENSSL_EXPECT*` and compile-only EVP/X.509/TLS feature probes. `Crypto` probes provider digests/ciphers/HKDF/SipHash via `EVP_*_fetch`, `Family`/`Reseed` use provider pkey APIs, family tooling uses checked EVP signing and PKCS#8 keys, TLS contexts use explicit client/server roles, I2PControl uses SHA-256, and PQ publication/selection is runtime-gated with `CanPublishPQ`/`HighestSupportedPQVersion`. No local compiler or test was run.
  - 2026-10-25 continuation: HKDF uses `EVP_KDF`/`OSSL_PARAM` on probed providers (legacy bridge retained for LibreSSL); CMake stores a backend/probe stamp, links one combined modern-API probe, probes both `SSL_set1_dnsname` and `SSL_set1_host`, and fails when neither exists; SipHash pins a 16-byte MAC and the probe signs; ML-KEM availability performs an encapsulate/decapsulate round trip; TLS contexts set an explicit 1.2 floor; I2PControl checks the certificate/key pair; reseed CN extraction is bounded; famtool writes its key atomically/private; DSA/ECDSA DER sizing, RSA modulus/digest bounds, Ed25519 digest/BN checks, ECIES/ElGamal failure propagation and secret cleansing were added; LeaseSet2/I2CP reject unavailable EncTypes and the preferred type follows installed keys.
  - Files: `build/CMakeLists.txt`, `libi2pd/Crypto.*`, `CryptoKey.*`, `IdentMetrics.cpp`, `Ed25519.cpp`, `Signature.*`, `Family.*`, `Reseed.cpp`, `LeaseSet.*`, `Destination.cpp`, `PostQuantum.*`, `RouterInfo.cpp`, `NTCP2.cpp`, `SSU2.cpp`, `SSU2Session.cpp`, `daemon/I2PControl.cpp`, `libi2pd_client/I2PTunnel.cpp`, `libi2pd_client/I2CP.cpp`, `tools/famtool.cpp`, `tests/test-openssl-capabilities.cpp`, `tests/test-leaseset2-enc-types.cpp`, `tests/check-build-system.cmake`.
  - Validation: `test-openssl-capabilities` and `test-leaseset2-enc-types` prepared; OpenSSL 3.0.2, 3.5.x, 4.0.0/4.0.3, LibreSSL and restricted-provider runs remain pending. No live TLS, PQ provider, famtool sign/verify or package run exists.
- [ ] **[CRY-226]** Complete the OpenSSL 4.0 provider/X.509/signature hardening pass.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Prepared changes cover modern HKDF, probe/link detection, SSL hostname fallback, SipHash size, ML-KEM KEM round-trip, DSA/ECDSA DER sizing, RSA fixed modulus, Ed25519 failure handling, ECIES/ElGamal bool results and cleansing, I2PControl key-pair check, TLS floors, bounded CN extraction, famtool atomic private writes, and LeaseSet2/I2CP EncType gating.
  - Residual: Java 2.14.0 vectors for Ed25519ph/type 8, blinding and NTCP2 `pq` list semantics; low-level EC_KEY/DSA fallback probes; `InitCrypto` fail-closed is wired in the daemon but restricted-provider CI and all backends remain unexecuted; Reseed/Family still parse PEM through a throwaway SSL object.
  - Validation: no compiler, CTest, OpenSSL tool, LibreSSL lane, fuzzer or live peer run for this increment.
- [ ] **[CRY-227]** Fix ECIES-X25519-AEAD-Ratchet NSR split selection and tagset exhaustion.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Pending `(receiveTagset, sendTagset)` splits are retained (bounded 8, 180 s) instead of overwriting `m_SendTagset`; the outbound tagset is promoted when the matching inbound tagset first consumes a tag (Java `firstTagConsumed`), so a lost latest NSR no longer breaks Bob→Alice traffic. A delayed NSR on an established session cannot rewind the tagset ID/index. Tag-index exhaustion marks the session send-exhausted but readable; the next send opens a new session instead of removing it.
  - Files: `libi2pd/ECIESX25519AEADRatchetSession.{h,cpp}`, `libi2pd/Garlic.{h,cpp}`, `tests/test-eciesx25519-ratchet-session.cpp`.
  - Residual: `m_SendTagset` is still written from the receive path without a lock held by send readers (pre-existing; TSan needed); the 8-entry bound is a local policy.
- [ ] **[CRY-228]** Harden the ratchet payload, tag window and secret handling.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. New Session Reply accepts only DateTime/Garlic/Options/Padding and cannot execute Termination/NEXT_KEY/SessionID/ACK or remove the session; `crypto.ratchet.inboundTags` is clamped to Java's 320; the spec-1c anonymous one-time NS path (flags section Java cannot parse) is removed while router-N stays `32+payload+16`; shared secrets and derived keys in NS/NSR/candidate/NEXT_KEY/router-N paths are cleansed.
  - Files: `libi2pd/ECIESX25519AEADRatchetSession.*`, `libi2pd/Garlic.*`, tests.
  - Residual: adaptive ratchet-vs-ElGamal ordering and the 200 ms per-destination New Session gate are unchanged (CRY-238).
- [ ] **[CRY-230]** Make X25519 key generation and ownership fail closed.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `X25519Keys::GenerateKeys`, `CreateECIESX25519AEADRatchetRandomKeys` and `LocalEncryptionKey::GenerateKeys` return bool; `PrivateKeys::GenerateCryptoKeyPair` rejects zero private/public material and takes the existing fallback; static-key, pool, NTCP2/SSU2/ratchet ephemeral consumers retry or fail closed; `RouterContext` refuses to persist a zeroed static key. `X25519Keys` is non-copyable with a safe move and derives/compares the caller-supplied public key.
  - Files: `libi2pd/Crypto.{h,cpp}`, `CryptoKey.{h,cpp}`, `Identity.{h,cpp}`, `Transports.cpp`, `RouterContext.cpp`, `ECIESX25519AEADRatchetSession.cpp`, tests.
  - Residual: a test-only keygen fault-injection seam is not available; provider failure paths remain unexercised.
- [ ] **[CRY-232]** Correct Ed25519 secret cleansing, canonical `S` and off-curve decoding.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. Blinded scalars and secret nonces use `BN_clear_free`; `BlindPublicKey`/`BlindPrivateKey` return bool and zero outputs on failure; the hand-rolled verifier rejects `S >= L` and compares with `CRYPTO_memcmp`; `DecodePoint`/`IsValidPublicKey` are fail-closed for off-curve points.
  - Residual: the provider-free Ed25519 signer remains variable-time on secret scalars (documented decision); `Ed25519::Verify` remains unused in production.
- [ ] **[B33-202]** Reject the two-byte b33 signature-type flag.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. Java 2.14.0 throws for `flags & 0x01`; local now rejects it and the hardening test pins rejection instead of canonicalization.
- [ ] **[CRY-233]** Reject RSA RouterInfo identities.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. Java `DatabaseEntry.verifySignature` rejects RSA for netDb entries (DoS policy); `RouterInfo::ReadFromBuffer(bool)`/`Update()` now reject RSA before verification, while the RSA primitive remains for SU3/local use. `test-routerinfo-rsa-reject` covers valid-signature rejection and an Ed25519 control.
- [ ] **[CRY-234]** Strict `leaseSetEncType` and inert unknown LS2 keys.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. Exact decimal tokens only; more than one hybrid or ElGamal+hybrid combinations are rejected like Java; unsupported types fail closed. Unknown LS2 encryption-key sections are retained (type + opaque length) for `GetNumEncryptionKeys`/`IsEncryptionKey` and are never selectable; known-type length mismatches still reject the LS2. Shipped defaults `6,4,0` became `6,4`.
  - Files: `libi2pd/Destination.{h,cpp}`, `libi2pd/LeaseSet.{h,cpp}`, `libi2pd/Config.cpp`, `tests/test-leaseset2-enc-types.cpp`.
- [ ] **[CRY-235]** ML-KEM provider probing, fallible hybrid init and PQ downgrade resistance.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. The LibreSSL probe performs generate/marshal/parse/encaps/decaps/compare and cleanses; `InitNoiseIKStateMLKEM`/`InitNoiseXKStateMLKEM`/`InitNoiseXKStateMLKEM1` return bool and callers fail closed; an SSU2 Retry (authenticated only by the public intro key) may change version only when the signed RouterInfo advertises that exact maximum, otherwise the attempt fails; the authenticated `IncompatibleVersion` fallback may only choose an advertised lower version; NTCP2 no longer randomly downgrades 1 in 4 PQ peers.
  - Files: `libi2pd/PostQuantum.{h,cpp}`, `NTCP2.{h,cpp}`, `SSU2Session.{h,cpp}`, tests `test-crypto-x25519-noise-elligator-mlkem-audit`, `test-ssu2-preauth`, `test-ntcp2-handshake-bounds`.
  - Residual: LibreSSL ML-KEM APIs and no-PQ/restricted-provider lanes are unverified; `MLKEMKeys::Encaps/Decaps` still take no buffer length.
- [x] **[CRY-236]** Fallible signing and LeaseSet2 self-verification.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. `Signer::Sign` returns `bool` and `Signer::SignVerified` publishes only after verifying against the supplied authority; failure leaves output unchanged. `PrivateKeys::SignVerified` and `OfflinePrivateKeys::SignVerified` validate expiry/type/key pair and `LocalLeaseSet2`/`LocalEncryptedLeaseSet2` self-verify before publication; `test-signature-identity-hardening`, `test-blinding-secret` and LeaseSet tests cover modern/historical/mismatch/reparse controls. Stale claims that `Signer::Sign` remains `void` and LeaseSet2 is not self-verified are corrected by source review.
- [x] **[CRY-237]** Secret-container capacity cleansing.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. `SecureBytes` cleanses the complete allocated capacity on destruction, clear, assignment, resize/shrink, reallocation and move (including allocation-failure paths), keeps the unused tail zero and provides a strong exception guarantee with a 16 MiB cap; no implicit vector/string conversion. It now owns `PrivateKeys` signing/offline keys, `B33OfflineKeys`, `LocalEncryptionKey` private scalars, `Destination::m_LeaseSetSecret` and streaming blinding auth secrets. Residual caveats: compatibility `std::vector`/`std::string` secret holders/parameters (`I2CPBlindingInfo` auth key/secret, `ParseLeaseSetSecretOption` string overload, tools/common secret helpers, configuration/auth strings) do not receive the full-capacity guarantee and must be converted or kept bounded. `test-secure-bytes` and extended `test-i2cp-blinding-info` are prepared; no compiler/CTest run.
- [ ] **[NET-173]** SSU2/NTCP2 PQ downgrade policy.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. SSU2 Retry version changes are bound to the signed RouterInfo advertisement (no silent downgrade from a forged Retry); the authenticated version-rejection fallback only selects an advertised lower version; NTCP2's 1-in-4 random classic choice is removed. Prepared `test-ssu2-preauth`/`test-ntcp2-handshake-bounds` cases.
- [ ] **[NET-174]** Fix garlic-clove netDb origin (DatabaseLookup and DatabaseStore).
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. A new `fromTunnel` marker distinguishes a clove of a garlic received directly from a peer from one that crossed an I2NP tunnel; `DatabaseLookup` is in the clove allowlist and is answered only for direct/direct-garlic origin (tunnel-origin still dropped). Token-bearing `DatabaseStore` keeps its token for Direct/DirectGarlic (store + DeliveryStatus) and is stored **without** token/ack/relay for TunnelGarlic. Prepared `test-netdb-clove-origin` and extended `test-tunnel-dsm-policy`.
  - Residual: router garlic delivered through an exploratory tunnel is still dropped in `TunnelPool::ProcessGarlicMessage` (no local destination); the marker is ready for that dispatch fix.
- [ ] **[NET-175]** Transport RouterInfo flood admission and netDb admission bounds.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `FloodRouterInfoConditional` requires floodfill mode, a non-blocked/banned key and the per-key FloodThrottler; NTCP2/SSU2 request-flood blocks use it. The netDb queue uses `PutIfBelow` (1024) with a dropped counter, and a deterministic 1000/4000 new-RouterInfo cap never drops updates and bypasses while reseeding.
  - Residual: Java's probabilistic `LIMIT_ROUTERS`/pdrop, go-away RouterInfo and `MAX_ROUTERS_INIT` load trimming remain (`DB-127`/`NET-176`); deterministic caps are a fork policy.
- [ ] **[NET-176]** RouterInfo freshness predicate completion.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. `IsRouterInfoStoreValid` adds Java's 54-minute `U`-cap and SSU-introducer rules and the 75-minute SSU-only/no-NTCP rule, gated on one hour of uptime, while keeping the zero-address grace, 2-minute future and 27-hour bounds. Prepared freshness-matrix vectors.
  - Residual: per-use expiry on selection, Java's dynamic `_ds>5000` clamp, probabilistic store admission and go-away RI remain (`DB-127`/`PARITY-020`).
- [ ] **[DB-126]** Durable, identity-bound RouterInfo persistence and shutdown flush.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Saves use `fs::AtomicWrite` (unique no-follow temp, fsync file+dir, rename); load accepts only `routerInfo-<base64>.dat` whose stem matches the parsed identity, deletes staging leftovers and mismatched files, and `NetDb::Stop` performs one bounded final persist after producers are quiesced.
  - Residual: netDb storage remains in-process (no privsep worker); AtomicWrite makes cache files 0600; a crash-left staging sweep still requires exclusive data-directory ownership.
- [ ] **[CONC-013]** Remove profile disk I/O from netDb selection locks and replace RouterInfos by generation.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `GetRouterProfileIfExists`/`GetProfileIfExists` never create or load and are used by every selection filter and store validation; `AddRouterInfo` installs the already-validated candidate instead of mutating the stored object and re-verifying under the map lock. Prepared `test-netdb-router-admission` (selection-no-IO, caps) and generation assertions.
  - Residual: `m_AcceptUpdates` ordering, throttle-map LRU eviction, asynchronous reseed and remaining live RouterInfo mutable state remain; RouterContext address-slot COW is fixed by AUDIT-DEC24-03.
- [ ] **[I2P-014]** Enforce MetaLeaseSet canonical form.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Java re-serialises a MetaLS2 with header `expires` = latest entry and revocation count 0 before verifying, so any other form fails Java signature validation. Local now rejects a header that differs from the latest entry and any revocation; the previous one-way clamp is obsolete.
  - Files: `libi2pd/LeaseSet.cpp`, `tests/test-leaseset2-java213-regression.cpp`.
  - Residual: a future spec that defines revocation processing must revisit the hard rejection; no Java-generated Meta vector is available.
- [ ] **[I2P-015]** Reject older encrypted-LeaseSet replies at the client cache.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. A type-5 reply is installed only if its signed outer published time is strictly newer than the cached entry; equal/older keeps the cached snapshot so an authentic replay cannot roll back the cache. Prepared `test-leaseset-encrypted-freshness`.
  - Residual: the test pins the contract helpers, not the private `HandleDatabaseStoreMessage` branch; a package-private seam would close that gap.
- [x] **[I2P-016]** Client-side MetaLeaseSet resolution.
  - Priority P2; Status Dropped (not a Java 2.14.1 parity gap). Java client send paths (`OutboundClientMessageOneShotJob`) reject a MetaLeaseSet with `STATUS_SEND_FAILURE_META_LEASESET` and do not follow/select its entries; `LookupDestJob` does not recursively resolve them. Native `Destination.cpp` accepts a verified pending Meta reply only for the matching request, never publishes indirect destinations in the routing cache, and I2CP `MakeSendCompletion` reports `eI2CPMessageStatusMetaLeaseSet` when the returned identity matches. The reverse blind-data cache remains a separate open candidate (`PROP-2005`).
- [ ] **[CPP-013]** Continue C++23 ownership and RAII in the remaining native structures.
  - Priority P1; Status Implemented / static; pending CI compilation/tests. `TunnelConfig` owns an ordered `vector<unique_ptr<TunnelHopConfig>>`, `GarlicDestination` no longer shares a mutable payload scratch buffer, `Piece::m_Data` is `unique_ptr<uint8_t[]>`, `UDPTunnel` uses `optional<thread>` plus `atomic<bool>`, and `Families` owns `EVP_PKEY` through RAII with checked signing/verification. Remaining residuals are Streaming packet-pool ownership, the ElGamal precomputation table and low-level OpenSSL wrappers in `Signature`/`Gost`.
  - Files: `libi2pd/TunnelConfig.*`, `Garlic.*`, `ECIESX25519AEADRatchetSession.cpp`, `libi2pd_client/Torrents.*`, `UDPTunnel.*`, `libi2pd/Family.*`, `tests/test-tunnelconfig-ownership.cpp`.
  - Validation: `test-tunnelconfig-ownership` prepared; ASan/UBSan/TSan, torrent and tunnel runtime runs pending.
- [ ] **[CPP-014]** Harden address-book persistence and Android recheck validation exposed by the native administration path.
  - Priority P1; Status Implemented / static; pending CI compilation/tests. The filesystem index is written through a same-directory temporary and renamed only after successful index/hosts writes, `Stop()` no longer materialises an empty authoritative index when none existed, oversized/unreadable identity files and non-EOF stream errors are rejected, failed adds remove an unreferenced identity, and the Android recheck/tracker candidates reject the engine's `0` “not found” id consistently.
  - Files: `libi2pd_client/AddressBook.cpp`, `tests/test-addressbook-admin.cpp`, Android `TorrentControl.java`/`TorrentControlTest.java`.
  - Validation: save-count/rollback, tellg/stream and Android command tests prepared; no filesystem fault injection, Gradle unit run or device test executed.
- [ ] **[CPP-015]** Apply the permanent modern-language utilization policy across C++23/OOP and Java 25.
  - Priority P1; Status Implemented / static; pending CI compilation/tests. `test-modern` and `test-transport-connector` are registered in CTest; `language-modernization-static` is registered as a compile-free `ci;docs;static` test and in the `skills-static` workflow job. AGENTS.md and the C++23/Android skills now require deliberate modern facilities and OOP/generic abstractions even without a measurable performance gain. The X25519 pre-generation worker uses `std::jthread`/`std::stop_token`/`condition_variable_any`; the TUI IPC server uses `std::jthread`/stop-token instead of a separate atomic flag; outbound NTCP2/SSU2/Yggdrasil selection now uses an `ITransportConnector` Strategy interface; the signing-key wire-size switch became a `constexpr` array/`optional`/ranges registry; the logger level parser uses a static range table. Android adds sealed `RouterCommand` records with an exhaustive pattern switch and a typed `LogLevel` enum. The 2026-10-25 continuation removes the ad-hoc `Defer`/`SaveStateHelper` vocabulary in favour of `modern::ScopeExit`, adds monadic `value_or`/`and_then` to `i2p::expected`, replaces `std::function`/`std::bind` memory-pool deleters with typed nested deleters (removing the NetDb member-pointer workaround), and turns the I2NP clove allowlist into a `constexpr` table. Feature availability and deliberate limits are documented in `docs/cpp23-migration.md` and `docs/android-java25.md`.
  - Files: `AGENTS.md`, `.agents/skills/openi2pd-cpp23/SKILL.md`, `.agents/skills/openi2pd-android/SKILL.md`, `libi2pd/Transports.*`, `libi2pd/TransportConnector.h`, `libi2pd/Log.cpp`, `daemon/TuiServer.cpp`, `libi2pd/Identity.cpp`, `libi2pd/Modern.h`, `libi2pd/Expected.h`, `libi2pd/util.h`, `libi2pd/NetDb.hpp`, `libi2pd/I2NPProtocol.cpp`, `libi2pd_client/AddressBook.cpp`, `libi2pd/ECIESX25519AEADRatchetSession.cpp`, Android `RouterCommand.java`/`RouterService.java`/`LogLevel.java`/`LogFilter.java`/`LogsFragment.java`, prepared `test-modern`/`test-transport-connector`/`RouterCommandTest`/`LogFilterTest`, `tests/CMakeLists.txt`, `tests/check-language-modernization.cmake`, `.github/workflows/build.yml`, `docs/cpp23-migration.md`, `docs/android-java25.md`.
  - Validation: static source/interface inspection only. No compiler, CTest, Gradle, JNI, OpenBSD, Windows, sanitizer, fuzz, device or live-peer run is attributed to this change.
- [ ] **[ANDROID-015]** Format Android Java sources with the clang-format Java profile and re-run Java compile/Lint/unit tests.
  - Priority P1; Status Implemented / static formatting; Java compile/Lint/tests pending.
- [ ] **[ANDROID-016]** Use Java 25 typed models and exhaustive dispatch in the Android service.
  - Priority P1; Status Implemented / static; pending Gradle/Android compilation and tests. `RouterCommandTest`/`LogFilterTest` are prepared pure-JVM tests but are not wired to a workflow step; no device or D8/R8 evidence exists. `RouterCommand` is a sealed interface with records and an exhaustive pattern switch in `RouterService`; `LogLevel` is a typed enum with switch expressions and `Optional` classification. Public action strings, native call ordering, foreground/startId behavior and the pre-existing typed filter thresholds are preserved.
  - Files: `android/app/src/main/java/dev/uhden/i2pd/router/RouterCommand.java`, `RouterService.java`, `LogLevel.java`, `LogFilter.java`, `LogsFragment.java`, `android/app/src/test/java/dev/uhden/i2pd/router/RouterCommandTest.java`, `LogFilterTest.java`.
  - Validation: `:i2pd:testDebugUnitTest`, Lint, D8/R8, APK and device tests remain pending manual CI; no Gradle run exists.
- [ ] **[I18N-001]** Add native en/es/ru/zh-Hans UI catalogs and language selection.
  - Priority P1; Status Implemented / static; pending CI compilation/tests. `I18N.cpp` is process-local and independent of the router client; `--lang`, `[tui] language`/`lang` and `LC_ALL`/`LC_MESSAGES`/`LANG` select English, Spanish, Russian or Simplified Chinese, with English fallback for unknown/Traditional tags. TUI `PutLine`/header/status paths and HTTP proxy messages use the catalog; `LC_NUMERIC` is pinned to C.
  - Files: `i18n/I18N.*`, `I18N_langs.h`, `English.cpp`, `Spanish.cpp`, `Russian.cpp`, `ChineseSimplified.cpp`, `tui/main.cpp`, `tui/TuiClient.*`, `daemon/Daemon.cpp`, `libi2pd/Config.cpp`, `build/CMakeLists.txt`, `contrib/i2pd.conf`, `man/i2pd-tui.1`, `docs/user-guide/configuration.md`.
  - Validation: `test-i18n-locale` and `i18n-static` prepared; no compiler, CTest, terminal or OpenBSD/Windows runtime run exists.
- [ ] **[I18N-002]** Ship Android en/es/ru/zh-CN resources and per-app language selection.
  - Priority P1; Status Implemented / static; pending Gradle/Lint/device tests. Complete translated catalogs are present with positional-placeholder parity; `locales_config`/`localeFilters` list the four languages; Settings uses `AppCompatDelegate.setApplicationLocales` without changing the device locale; `check-android-locales.pl` replaces the English-only guard.
  - Files: `android/app/src/main/res/values/strings.xml`, `values-es/strings.xml`, `values-ru/strings.xml`, `values-zh-rCN/strings.xml`, `res/xml/locales_config.xml`, `build.gradle`, `AndroidManifest.xml`, `SettingsFragment.java`, `UiFormat.java`, `LocaleResourceTest.java`, `android/tools/check-android-locales.pl`.
  - Validation: Android resource parity guard passes statically; AAPT2/Lint/unit/device and per-app locale recreation remain pending manual CI.
- [ ] **[I18N-003]** Complete TUI/tool catalog coverage and width/layout validation.
  - Priority P1; Status Partially implemented / static; TUI help, compact tabs, summaries, duration units and known engine errors now use catalogs. Standalone tools beyond autoconf_i2pd and unknown diagnostic bodies remain separate coverage work. Translated help wraps before scrolling; UTF-8 deletion and exact-column combining marks have prepared regressions. ncursesw/Windows layout and tool locale behavior remain Pending CI tests.
  - Files: `tui/main.cpp`, `tui/TerminalUnix.cpp`, `i18n/*`, `tools/*.cpp`, `tests/test-i18n-locale.cpp`, `tests/check-i18n.cmake`.
  - Validation: static source inspection only; no terminal, tool, OpenBSD/Windows or manual CI run exists.

## C. Security and concurrency

- [ ] **[SEC-026]** Harden BOB and I2PControl secrets, asynchronous lifetime and bounded control-plane admission.
  - Priority P0/P1; Status Implemented / static; BOB secret operands are redacted and tunnel callbacks use weak ownership plus stopped-state gates. I2PControl uses bounded TLS admission, phase deadlines, asynchronous bounded HTTP reads, token/authentication quotas, non-loopback default-password refusal and atomic private PEM replacement.
  - Files: `libi2pd_client/BOB.*`, `daemon/I2PControl.*`, `libi2pd/FS.*`, `build/CMakeLists.txt`, `tests/check-control-security.cmake`, security docs and owning skills.
  - Validation: `control-security-static` prepared; manual CI compilation, security/memory labels, TLS slow-client/fragmentation, BOB STOP/CLEAR ASan/UBSan/TSan and POSIX/Windows file-authority tests pending.

- [ ] **[SEC-027]** Close the 2026-10-25 cross-thread lifetime, handle and handshake findings.
  - Priority P0/P1; Status Implemented / static; pending CI compilation/tests. A `Stream` now holds a `shared_ptr<StreamingDestination>` and `StreamingDestination::Stop()` marshals to the owner io_context (bounded wait) instead of cancelling timers from the SAM thread; `ClientDestination` guards the default/per-port streaming destinations with `m_StreamingDestinationsMutex` and only invokes them after dropping the lock. `RouterInfo::SSUExt` snapshots introducers under a mutex for SSU2 session selection/HolePunch verification while `UpdateIntroducers`/local add/remove/update and `RouterContext` clears take the same lock; out-of-sequence reassembly is bounded to 512 fragments and one `I2NP_MAX_MESSAGE_SIZE` per incomplete message (`test-ssu2-session-fragment-bounds` exercises the caps, counter release and a TSan-oriented `SSUExt` snapshot reader/writer pair). `TorrentFile` serializes `Save`/`Load`/`Open`/`Close`/`Complete`/authority replacement with `m_Mutex`, and its inactivity timestamp is atomic. SOCKS defers pipelined input until the RFC 1929 reply write completes, both proxies bound handshake time, and `ServiceAcceptor` caps concurrent handlers at 1024. `I2PControlService::Stop()` detaches instead of self-joining; the Android SAF `SafEnv` clears a pending `PushLocalFrame` exception.
  - Files: `libi2pd/Streaming.*`, `libi2pd/Destination.*`, `libi2pd/RouterInfo.h`, `libi2pd/RouterInfo.cpp`, `libi2pd/RouterContext.cpp`, `libi2pd/SSU2.cpp`, `libi2pd/SSU2Session.cpp`, `libi2pd_client/Torrents.{h,cpp}`, `libi2pd_client/SOCKS.cpp`, `libi2pd_client/HTTPProxy.{h,cpp}`, `libi2pd_client/I2PService.h`, `daemon/I2PControl.cpp`, `daemon/I2PControlHandlers.cpp`, `android/app/src/main/cpp/i2pd_android.cpp`, `tests/check-control-security.cmake`.
  - Residual: `TorrentsTunnel::InitTorrentFiles` still ran filesystem discovery and object mutation on the disk worker at that point; it was later split statically into disk observation plan and service-thread commit by `PROP-2065` in the December 25 continuation. Pool lifetime, endpoint snapshot, RouterInfo address-slot COW and datagram receiver lifetime are corrected by AUDIT-DEC24-03/06, while ratchet crypto-context serialization remains under SEC-025.
  - Validation: `control-security-static` pins the new contracts and the existing ASan+UBSan/TSan jobs run it; no compiler, sanitizer, Gradle/JNI, device or live-peer run is attributed to this change.

- [x] **[SEC-001]** Fix base64 lazy-table race and invalid alphabet/padding acceptance.
  - Status Implemented; `tests/test-base-64` passed on Linux.
- [x] **[SEC-002]** Harden SU3 header parsing and bounded allocations in reseed.
  - Status Implemented / static; `tests/test-su3-bounds.cpp` provides malformed/truncated/oversized header cases; not compiled/run.
- [x] **[SEC-003]** Lock netDb counters and reseed state.
  - Status Implemented; TSan pending.
- [x] **[SEC-004]** Add lock-safe peer snapshot and use it in TUI/I2PControl.
  - Status Implemented; TSan pending.
- [x] **[SEC-005]** Strict HTTP header/Content-Length/chunk/URL port parsing.
  - Status Implemented; unit tests passed on Linux.
- [x] **[SEC-006]** Use constant-time comparison for integrity hashes.
  - Status Statically reviewed; no timing test.
- [ ] **[SEC-007]** Add truncated/malformed SU3 regression fixture.
  - Priority P1; Status Implemented / static; `tests/test-su3-bounds.cpp` covers malformed/truncated/oversized headers; not compiled/run.
- [ ] **[SEC-008]** Run and triage ASan/UBSan/TSan; fix findings.
  - Priority P0; Status CI jobs prepared / pending dynamic execution; `.github/workflows/build.yml` adds independent ASan+UBSan and TSan jobs that build and run the full CTest suite without suppressions. No sanitizer run exists for the current tree.
- [ ] **[SEC-009]** Fuzz TUI/HTTP parsers and add NTCP2/SSU2/I2NP/RouterInfo/LeaseSet/SU3 targets.
  - Priority P1; Status Partially implemented / static; all fifteen libFuzzer targets are registered in CMake with checked-in corpora, per-target bounds and the manual `Fuzzing` workflow. NTCP2 block/SAM/I2CP/I2NP-database harnesses exist; a packet-level SSU2 harness, dedicated SSU2/NTCP2 socket seeds and dynamic fuzz results remain pending, so this row stays open.
- [ ] **[SEC-010]** Audit all JNI local/global references, exceptions and ownership.
  - Priority P0; Status Implemented / static, dynamic pending; no global refs, stored Java objects or unbounded local-ref growth found. `NewStringUTF` was replaced by bounded UTF-8-to-UTF-16 decoding, so ordinary and supplementary characters/NUL no longer depend on modified UTF-8. C++ allocation exceptions at outer JNI boundaries remain a device/CI check; no runtime claim.
- [ ] **[SEC-011]** Audit Android exported components, intents, permissions and storage.
  - Priority P0; Status In progress; see `docs/android-modernization.md`.
- [ ] **[SEC-012]** Validate TUI IPC peer-UID rejection and malformed-client behavior dynamically.
  - Priority P1; Status Partially implemented / static; Unix peer UID path exists and Windows DACL policy is implemented; no second UID/account runtime test.
- [ ] **[SEC-013]** Review cryptographic buffer wipes and secret lifetime in tools and daemon.
  - Priority P1; Status Partially implemented / static; checked BIGNUM/X25519/ECIES/key bounds, stricter b33/ECIES parsing, bounded Garlic writes, strict reseed deflate/HTTP limits, and new crypto/reseed regressions. Tool outputs now use owner-only POSIX permissions/no-follow writes, bounded stdin/path input and explicit sensitive-buffer wipes. No ASan/UBSan or secret-lifetime dynamic test executed.

## D. Build, dependencies, packaging

- [x] **[BUILD-001]** Remove GNU make dependency; POSIX make front-end delegates to CMake/Ninja.
  - Status Implemented; `bmake` full build passed before later changes.
- [x] **[BUILD-002]** Require C++23 and explicit dependency minimums.
  - Status Implemented / static, CI pending; `docs/dependencies.md` and CMake enforce compiler C++23, OpenSSL 3.0.2 / LibreSSL 4.0, zlib 1.2.11, Boost 1.74 core, Boost 1.81 JSON/URL where torrents are enabled, and MiniUPnPc 2.2.6/API 17 for UPnP (API 18 used when available). Build/dependency matrix execution pending.
- [x] **[BUILD-003]** Replace source globs with explicit lists and target-scoped CMake.
  - Status Implemented; CMake configure/build passed on Linux.
- [x] **[BUILD-004]** Integrate tests with CTest and add TUI/tools tests.
  - Status Implemented; 16/16 passed before firewall test; firewall test built.
- [x] **[BUILD-005]** Re-run full CMake and POSIX-make builds after all recent changes.
  - Priority P0; Status historical only: Linux/GCC 16 builds and 42/42/48/48 CTest results predate the current static-only policy. The current worktree is pending manual CI compilation, POSIX-make and install checks.
- [x] **[BUILD-010]** Static CMake/POSIX-Make portability audit.
  - Priority P0; Status Implemented / static; removed non-POSIX make syntax, hard-coded MiniUPnPc/MSYS2/Inno paths and automatic `git pull`; split `i2pd_privsep` into its own CMake component; added complete POSIX `configure/build/tools/test/check/install` targets; added `I2PD_INSTALL_DOCS` and Android-only JNI validation; the compile-free `build-system-static` CTest check now scans Makefiles, top/tools/tests/Android CMake, generator default, component/target scope, globs, downloads and absolute paths. `cmake -P tests/check-build-system.cmake` passed locally; no configure/build/install/CTest execution.
- [ ] **[BUILD-006]** Validate CMake install and package config export.
  - Priority P1; Status Partially validated (install passed earlier); re-check.
- [ ] **[BUILD-007]** Validate Debian/RPM packaging with CMake/Ninja.
  - Priority P2; Status Pending.
- [ ] **[BUILD-008]** Validate OpenBSD CMake/Ninja/LibreSSL build and port integration.
  - Priority P0; Status Blocked on user/OpenBSD environment.
- [ ] **[BUILD-009]** Validate Windows build and toolchain.
  - Priority P1; Status Pending.
- [ ] **[BUILD-010]** Validate Android Gradle/JNI build with SDK/NDK and dependency prefix.
  - Priority P0; Status Partially validated: Java compile passed; APK/native/Lint deferred to CI.

## E. Web console removal and TUI

- [x] **[TUI-001]** Remove HTTP admin console, resources, options, Win32 menu and docs.
  - Status Implemented; source removed and build passed.
- [x] **[TUI-002]** Implement versioned local IPC with bounds and peer authorization.
  - Status Implemented / static; bounded snapshots plus typed `ADMIN TRANSIT` and
    `ADMIN LOGLEVEL`; Linux AF_UNIX session tested historically; Windows
    named-pipe transport implemented/static but not runtime-tested.
- [x] **[TUI-003]** Implement shared TUI client with status/peers/connections/tunnels/netDb/logs.
  - Status Implemented / static; ncursesw live session tested historically;
    Win32/VT backend implemented/static.
- [x] **[TUI-004]** Show local destination b32 addresses in TUI.
  - Status Implemented / static; dedicated Destinations view using the bounded
    `DESTINATIONS` snapshot, separated from NetDb. Pending CI.
- [ ] **[TUI-005]** Add safe administrative router commands via the daemon main-loop queue.
  - Priority P1; Status Implemented / static, pending CI compilation/tests.
    The fixed daemon-owned queue now executes reseed, reload, shutdown/cancel,
    bandwidth, share, transit, online/offline transport state, log reopen, log
    level and bounded address-book mutations.
    A command whose IPC wait expires is still executed exactly once; only its
    result is discarded, and the client receives typed error codes.
- [ ] **[TUI-006]** Test resize, reconnect, signal handling and long-running log streaming.
  - Priority P1; Status Windows/console/named-pipe tests prepared. Added prompt
    suspension below the minimum terminal size and log-cursor reset after a
    daemon restart; no runtime resize/reconnect/signal/log-stream execution.
- [ ] **[TUI-008]** Add a bounded, validated configuration view/editor to the TUI without exposing keys or raw files.
  - Priority P2; Status Implemented / static (read-only view); `I2PDTUI/1 CONFIG` returns a typed allowlist snapshot and no writer exists. Editing still requires a main-loop command queue; runtime/CI pending.
- [ ] **[TUI-007]** Re-run TUI tests after Android/tools/docs integration.
  - Priority P1; Status Test suites extended for Windows/console/pipe contracts; no build or CTest execution.
- [ ] **[TUI-009]** Extract the shared terminal interface and implement the Win32 console/VT backend without ncurses/PDCurses.
  - Priority P1; Status Implemented / static; `Terminal.h`, `TerminalUnix.cpp`, `TerminalWin32.cpp`; Windows runtime validation pending.
- [ ] **[TUI-010]** Implement secure Windows Named Pipes for TUI IPC with DACL, server identity checks, bounded I/O and reconnection.
  - Priority P1; Status Implemented / static; `TuiServerWin32.cpp`, `TuiClientWin32.cpp`, `TuiWin32Ipc.*`; cross-user and service-account validation pending.
- [ ] **[TUI-011]** Integrate the Windows TUI/IPC into CMake, tests, manual Windows CI and documentation.
  - Priority P1; Status Implemented / static; native MSVC/Clang builds, CTest and DACL runtime checks pending.
- [x] **[TUI-012]** Expand the main TUI navigation, Status statistics and NetDb/Destinations panels.
  - Priority P2; Status Implemented / static; tabs now cover Status, Peers,
    Connections, Tunnels, Torrents, NetDb, Logs, Services, Help, Destinations
    and Config. Added live connection filtering, router/LeaseSet directories
    with encryption type and aged timestamps, a bounded client-service
    inventory, log text search, daemon log-level control, transit toggle and a
    60-sample bandwidth history; official semantic theme roles and both
    terminal backends are preserved. Pending CI/terminal resize and
    narrow-width checks.
- [ ] **[TUI-013]** Complete bounded TUI panel/error-state hardening.
  - Priority P1; Status Implemented / static, pending CI compilation/tests.
    `SERVICES` is a read-only bounded snapshot of client/server tunnels,
    proxies and protocol servers with no keys or paths. The Torrents view
    preserves session totals and the status/netDb panels expose complete
    bounded fields. Remote error codes are preserved by the client, destructive
    prompts cannot be committed while the terminal is too small, and a daemon
    restart resets the log cursor. The continuation adds Status scrolling over
    the fixed fields, a stale marker for every cached panel after disconnect,
    one address-book auxiliary request per slow pass instead of four blocking
    requests in one tick, invalid/C1/bidi sanitisation for all untrusted text,
    `q`-returns-from-detail semantics, protocol/version and log-drop fields,
    the transport online/offline confirmation and log-reopen keys, and a
    Windows console control handler. Terminal/service/queue regressions are
    prepared; no ncurses session or CTest run exists.
- [ ] **[TEST-019]** Execute the Windows TUI/IPC test matrix: console lifecycle, resize, UTF-16, Named Pipe I/O, DACL denial and reconnect.
  - Priority P0; Status Tests registered / not executed; requires a real Windows host and second account.
- [ ] **[TEST-020]** Run ownership/RAII regressions for Streaming, LeaseSet/Identity, NTCP2/Transports and TorrentsDHT.
  - Priority P0; Status `test-streaming-buffer`, `test-crypto-audit-bounds`, `test-blinding-b33-strict`, `test-reseed-zip-bounds`, `test-ssu2-routerinfo-bounds`, `test-torrents-security`, `test-log-lifecycle` and `test-tui-ipc-regression` are registered; none compiled/run.

## F. Tools

- [x] **[TOOL-001]** Import all 15 i2pd-tools and build them against in-tree libraries.
  - Status Implemented / static; all 15 native targets plus the Perl client are in the CMake graph, inventory/source/provenance tests are registered, and packaging paths are updated. Historical local smoke/CTest results predate the current tree.
- [x] **[TOOL-002]** Remove tool submodule, GNU make, dependency-download script.
  - Status Implemented.
- [x] **[TOOL-003]** Modernize key/base64/file handling and fix verifyhost/regaddr leaks.
  - Status Implemented / validation pending.
- [x] **[TOOL-004]** Add tools smoke test to CTest.
  - Status Implemented; passed on Linux.
- [x] **[TOOL-005]** Audit all remaining tools (`vain`, `autoconf_i2pd`, `keyinfo`, `famtool`, family/address tools) for memory/concurrency/security.
  - Priority P1; Status Implemented / static; `vain` ownership/parsing/threading hardened; firewall and key/address validation prepared; dynamic Windows/address tests pending.
- [x] **[TOOL-006]** Add per-tool regression tests beyond smoke coverage.
  - Priority P2; Status Implemented / static; `tools-regressions` adds key/address/registration/family/base64/offline/vanity CLI vectors plus a scripted `autoconf_i2pd` transcript; `tools-inventory` checks every artifact and source and the pinned upstream manifest. CI execution pending.
- [x] **[FIREWALL-001]** Refactor routerinfo into endpoint model and four backends.
  - Status Implemented / static; common `Endpoint` model and independent iptables/ip6tables, nftables, Windows PowerShell and PF renderers. Pending current CI unit test.
- [x] **[FIREWALL-002]** Preserve legacy `-f` output.
  - Status Implemented / static; byte-for-byte legacy fragment regression retained. Pending current CI unit test.
- [x] **[FIREWALL-003]** Add nftables family/table/chain options and identifier validation.
  - Status Implemented / static; family mismatch is filtered, table/chain identifiers are bounded, and standard inbound/forward chain names are rejected.
- [x] **[FIREWALL-004]** Add Windows PowerShell and PF renderers.
  - Status Implemented / static; both emit outbound-only rules and never execute the firewall.
- [x] **[FIREWALL-005]** Add CLI help, conflict validation and deduplication.
  - Status Implemented / static; malformed RouterInfo files now fail before hash/address access.
- [ ] **[FIREWALL-006]** Run `test-routerinfo-firewall` and tools smoke test.
  - Priority P0; Status Historical local 17/17 CTest only; current tree is pending manual CI compilation/tests. Do not treat the historical result as validation of the current generators.
- [ ] **[FIREWALL-007]** Dynamic syntax validation with `iptables-restore --test`, `nft -c`, `pfctl -nf`, Windows test host.
  - Priority P1; Status Prepared, not executed; commands are documented in `docs/tools/routerinfo.md`.
- [x] **[FIREWALL-008]** Add link-local/IPv4-compatible rejection, malformed-RouterInfo CLI coverage and outbound-only assertions.
  - Priority P0; Status Implemented / static; `test-routerinfo-firewall` and `tools-smoke` updated; malformed RouterInfo is checked through every backend and legacy `-f`; pending CI execution.
- [x] **[FIREWALL-009]** Revalidate the common endpoint at the rendering boundary and align IPv4/IPv6 CLI documentation.
  - Priority P1; Status Implemented / static; `IsValidEndpoint` rejects manually assembled endpoints, non-canonical addresses, invalid transports and family mismatches before any backend renders; `routerinfo` documentation and `tools/README.md` now state that `-6` selects IPv6 in every mode. Pending CI.

## G. Documentation

- [x] **[DOC-001]** Import i2pd_docs_en Markdown, MkDocs config and local images.
  - Status Implemented / static; historical imported snapshot `30ddc4c7c74e055fc858ecff3ae6f69d1a73ab5e`, 46 files. The current comparison pin is `3b734b1cc364ff6972fa37fa28c109ce773e81dd` (verified 2026-12-30); the official tree contains no HTML pages, so the HTML-to-Markdown conversion was a no-op for the imported snapshot.
- [x] **[DOC-002]** Adapt configuration/build docs for C++23, CMake/POSIX Make, TUI and no web console.
  - Status Implemented / static; C++23/CMake, TUI, BitTorrent, Android, Perl and OpenBSD guides reviewed. The torrent tunnel settings were restored with the removed web option and optional loopback RPC documented.
- [x] **[DOC-003]** Add per-tool documentation and tool index.
  - Status Implemented.
- [x] **[DOC-004]** Add architecture, dependencies, C++23, build, TUI, security and testing reports.
  - Status Implemented.
- [x] **[DOC-005]** Validate all internal Markdown links and MkDocs navigation.
  - Priority P2; Status Implemented / static; `tools/scripts/check-doc-links.pl docs` passes on 100 Markdown files and validates local heading/anchor fragments. MkDocs publication was not executed.
- [ ] **[DOC-006]** Complete `.agents/audits/interoperability/INTEROPERABILITY.md` with Java class/function references.
  - Priority P0; Status Implemented / static; Java 2.13.0 matrix, I2P evidence table and NET-116..NET-133, LS-104..LS-108, DB-101..DB-103, TU-101, SAM-105..SAM-109, DG-104, STR-101..STR-103, I2CP-103/I2CP-104 and crypto rows updated; dynamic evidence pending.
- [x] **[DOC-007]** Record upstream docs/tools commits and manual sync procedure.
  - Status Implemented / static; `docs/upstream-sync.md`, `contrib/upstream/`, current comparison pin `3b734b1cc364ff6972fa37fa28c109ce773e81dd` and historical imported snapshot `30ddc4c7c74e055fc858ecff3ae6f69d1a73ab5e`; manual comparison only, no automatic overwrite. `docs-path-map.txt` records the two renamed BitTorrent pages, and `sync.sh --docs` verifies upstream coverage, missing local targets and HTML sources before printing diffs.
- [x] **[DOC-008]** Update Android architecture/JDK 25 documentation and validation status.
  - Priority P1; Status Implemented / static; `docs/devs/building/android.md`, `docs/android-java25.md`, `docs/android-modernization.md` and `android/README.md` describe OpenJDK 25/toolchain pins, D8/R8/ART limits, JNI changes and pending CI.
- [x] **[DOC-009]** Integrate the current upstream nested torrent guide/RPC reference and remove the flat duplicate.
  - Priority P1; Status Implemented / static; nested `built-in-torrent/` guide and adapted `torrents-rpc.md`; MkDocs nav/README links updated; link checker passes. Dynamic MkDocs/APK/daemon validation pending.
- [x] **[DOC-010]** Audit full upstream documentation coverage, remove duplicate pages and align fork guides with the real code.
  - Priority P1; Status Implemented / static; 46 upstream files are classified as 44 direct imports plus 2 mapped torrent pages; 74 fork-owned local paths (61 Markdown pages plus 13 assets) remain local (76 local-only paths including the two renamed pages); there are no HTML sources at the pinned commit. The inline torrent-RPC `<a id>` anchors were converted to Markdown `{#...}` anchors with `attr_list`; the old flat torrent guide and `interop-matrix.md` duplicate were removed. `sync.sh --docs` reports `Coverage OK`, and the link checker validates local anchors. Installation, configuration, Android JNI and platform guides were corrected against the CMake/source tree. MkDocs publication and CI/device validation remain pending.

## H. Android (OpenJDK 25)

- [x] **[AND-001]** Import app-android sources and JNI into `android/`.
  - Status Implemented.
- [x] **[AND-002]** Replace ndk-build with CMake/JNI target; remove submodule.
  - Status Implemented; native build not executed.
- [x] **[AND-003]** Remove WebView admin console, `[http]` options and broad storage permissions.
  - Status Implemented.
- [x] **[AND-004]** Add native status summary and remove web-console JNI method.
  - Status Implemented / validation pending.
- [x] **[AND-005]** Upgrade Gradle wrapper to 9.8.1 and AGP to 9.4.1.
  - Status Implemented / static; wrapper and AGP pins are current. A historical Gradle 9.8.1 run predates the latest lifecycle/JNI edits; current evaluation is pending CI.
- [x] **[AND-006]** Require JDK 25+ at Gradle evaluation and via Java toolchain.
  - Status Implemented / static; the root build rejects a Gradle JVM below 25 and the app toolchain requests exact JDK 25. Historical JDK 27 execution is not current validation; exact JDK 25 resolution is pending CI.
- [ ] **[AND-007]** Verify Gradle/AGP with OpenJDK 25 installed, `compileSdk 37`, NDK r30 LTS.
  - Priority P0; Status CI job prepared; Gradle unit tests, `lintDebug`, native arm64 JNI link and arm64 debug APK build are wired, and the job installs platform 37, Build Tools 36.0.0 and NDK 30.0.16248370. No current run exists for the uncommitted tree; instrumentation remains device-only.
- [ ] **[AND-008]** Build APK/DEX and run Android Lint/Error Prone.
  - Priority P0; Status CI job prepared / pending execution; no APK or Lint result is claimed.
- [x] **[AND-009]** Refactor Java sources (records, switch expressions, sealed types, lifecycle separation).
  - Priority P1; Status Implemented / static; immutable records, exhaustive switch expressions and modern pattern switches are used; service/UI ownership and the service-owned graceful deadline are documented. Dynamic compile/device validation pending.
- [x] **[AND-010]** Audit JNI references, exceptions, threads and shutdown races.
  - Priority P0; Status Implemented / static; native strings are decoded from ordinary UTF-8 to UTF-16 before `NewString` (no `NewStringUTF` modified-UTF-8 mismatch), data-directory access is mutex-protected, and native start failure propagates. C++ allocation exceptions at outer JNI boundaries remain a device/CI check; no runtime claim.
- [x] **[AND-011]** Test service lifecycle, rotation, background execution and restart.
  - Priority P1; Status Implemented / static; start/stop/restart and restart-flag separation reviewed; the app now stops itself on an explicit stop and on the API-35 timeout. The graceful deadline is owned by `RouterService` and enqueues native stop on its worker; `DaemonWrapper` publishes an explicit `stopping` state and no longer uses a `java.util.Timer`. `RouterServiceLifecycleTest` binds/unbinds the non-exported service without starting the daemon; pure-JVM tests and the instrumentation smoke test are prepared; emulator/device run pending.
- [x] **[AND-012]** Document exact JDK/Gradle/AGP/SDK/NDK matrix and Java 25 vs ART limitations.
  - Priority P1; Status Implemented / static; Java 25, FGS type, auto-start and validation limitations documented.
- [ ] **[AND-013]** Evaluate/implement an isolated router process with Binder/AIDL or a bounded same-process alternative; do not expose raw JNI or storage to UI.
  - Priority P1; Status Pending; current `RouterService` is same-process LocalBinder and deliberately non-exported. The Android CMake graph sets `WITH_BINARY=OFF` and does not link `i2pd_privsep`; the native supervisor/log worker and the planned network/storage/crypto workers do not create an Android process boundary. `PRIVSEP-012` tracks the process/UID migration; no raw JNI or storage is exposed to UI.
- [ ] **[AND-014]** Validate the `specialUse`/`dataSync` foreground-service split, Android 15 timeout policy, boot restrictions and Play Console declaration.
  - Priority P0; Status Pending device/Play review; manifest/service changes and the API-35 timeout callback are implemented and statically reviewed only.
- [ ] **[AND-019]** Enable UPnP by default in the Android app with a working native dependency and permission model.
  - Priority P0; Status Implemented / static, CI/device pending; `WITH_UPNP=ON` in the JNI graph, MiniUPnPc in the Android vcpkg manifest, `upnp.enabled=true` and the Settings toggle/name restored, `ACCESS_LOCAL_NETWORK` requested on API 37+, and a Wi-Fi multicast lock held while the router runs. JNI link, permission flow, gateway discovery and APK/Lint/device behavior remain unvalidated.

- [ ] **[AND-020]** Harden Android JNI string, diagnostic and native-call boundaries.
  - Priority P0; Status Implemented / static, CI/device pending; inbound Java strings are decoded from UTF-16 to ordinary UTF-8, rejecting embedded NUL and unpaired surrogates; start diagnostics are bounded/sanitized. The SAF bridge install and library load no longer happen on the service main thread.
- [ ] **[AND-021]** Complete SAF grant/export/teardown lifecycle.
  - Priority P0; Status Implemented / static, device pending; tree selection validates tree/read-write grants, reference-counts shared URIs before releasing replaced/detached grants, and detaches a plain torrent removal. Export now allows progressive growth to the declared length and has an explicit finish/abort operation that requires exact final size and truncates failed/cancelled targets. Read/write rechecks the persisted grant, regular-file size and document ID, so same-length replacement and truncation fail closed. Close/release no longer retire the broker on a client timeout, broker close is queued through a reaper, cancellation is operation-scoped, and created-document names are verified. Session-scoped AIDL authorization and moving import/create document reads into the broker remain pending.
- [ ] **[AND-022]** Separate router/document/torrent/presentation Android processes.
  - Priority P0; Status Pending; `android:process` gives crash/lifetime containment but not a new UID; `isolatedProcess` cannot retain persisted SAF grants; INTERNET is per-UID. A typed `IRouterControl` AIDL plus a companion-UID design is required before claiming privilege separation. Activity destruction already does not stop transfers; preserve `stopWithTask=false` and `should_run`.
- [ ] **[AND-023]** Preserve queued command completions across service destruction.
  - Priority P0; Status implemented by static analysis; `RouterService.onDestroy` now removes only the poll and graceful-stop callbacks instead of `removeCallbacksAndMessages(null)`, so an in-flight import/SAF command cannot leave `RouterViewModel.importingTorrent` latched. Pending JVM/instrumentation regression and device lifecycle run.
- [ ] **[AND-024]** Replace the blocking restart busy-wait with callback sequencing.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. DeferredRestart retains one cancellable generation ticket and admits restart after the old start finishes cleanup; no sleep/poll occupies the control FIFO. Owner authority is acquired before the wrapper state monitor; launch and completion run outside it. Stop/replacement invalidate queued continuations. Failed thread launch restores state and releases the running flag. JVM regressions prepared; a permanently blocked native start leaves one pending ticket until cancellation, with JNI/device validation still open.
- [ ] **[AND-025]** Move SAF grant persistence off the UI thread.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Grant mutations and status queries run on bounded `safWorker`; success, invalid-input and queue-rejection completions use `TorrentSafCallbackPublisher` with a captured service-owner epoch checked at delivery. Publisher lifetime regressions and a compile-free source contract are prepared; device evidence remains pending.
- [ ] **[AND-026]** Gate and bound the SAF broker process.
  - Priority P1; Status implemented by static analysis; broker binding is lazy on first `root()`/`configured()` use, and retries stop after six attempts with a terminal status instead of spawning/killing `:torrent_storage` forever. Pending no-grant process assertion and device policy-failure test.
- [ ] **[AND-027]** Establish one process-wide native daemon owner.
  - Priority P1; Status Pending; a recreated `RouterService` creates a new `DaemonWrapper`/executor while the old native stop may still run. A static owner or process-wide lock is required; no claim of serialization is made.
- [ ] **[AND-028]** Keep instrumentation tests on the API 29 floor.
  - Priority P0; Status implemented by static analysis; `TorrentSafStorageTest` no longer uses `String.repeat` (API 33) and uses a local builder. API 29 instrumentation execution remains pending.
- [ ] **[AND-029]** Prove Java 25 class-file → D8/R8 → DEX and native packaging in manual CI.
  - Priority P0; Status in implementation; the Android job now asserts class-file major 69, builds unsigned release/lintRelease, checks the APK contains `lib/arm64-v8a/libi2pd.so`, links JNI with project warnings/hardening and hidden visibility, and documents the ABI/API/device matrix. AGP's D8/R8 version is still unpinned; class-file 69 DEX generation, release R8, other ABIs, AAB and device tests remain unvalidated.
- [ ] **[AND-030]** Tighten Android resource/Lint and edge-to-edge lifecycle.
  - Priority P1; Status pending; Lint now requests text/XML reports and the workflow reads the reports path, but hardcoded Java strings, unused resources, release Lint, baseline/profileable debug builds and API 35+ inset handling remain open.
- [ ] **[AND-031]** Dashboard diagnostics and reseed surface.
  - Priority P1; Status implemented by static analysis; the dashboard shows the native router status/error detail and a bounded Reseed action gated by connected/not-reseeding state. Pending device UI regression.
- [ ] **[AND-032]** Configuration and notification remediation.
  - Priority P1; Status implemented by static analysis; listening port is editable with the existing port validator/restart apply mode, and Settings links to the app notification settings with an enabled/disabled summary. Pending Settings UI tests.
- [ ] **[AND-033]** Statistics live/peak values.
  - Priority P1; Status implemented by static analysis; download/upload cards show the instantaneous rate alongside the 15 s average and the chart reports its retained-window peak. Chart history still needs ViewModel ownership across detail navigation.
- [ ] **[AND-034]** Log filtering and accessibility.
  - Priority P1; Status implemented by static analysis; filter chips now mean minimum severity (Warn includes errors), logic is a pure JVM `LogFilter`, log rows are one screen-reader stop, filters wrap, and the summary is a polite live region. Device TalkBack run pending.
- [ ] **[AND-035]** I2PSnark bulk controls and session identity.
  - Priority P1; Status implemented by static analysis; validated Start all/Stop all/Reannounce all commands and the session name in the status line. Device layout/TalkBack execution, queue/bandwidth controls, SAF source seeding and visible per-tunnel inventory remain open.
- [ ] **[AND-036]** Device UI regression lane.
  - Priority P0; Status prepared only; `UiContractTest` checks dashboard/status/reseed, statistics labels, log wrapping/live region and screen-reader row grouping, but the manual Android job still assembles rather than executes instrumentation and no device/API matrix exists.
- [x] **[AND-018]** Replace the graceful-stop `java.util.Timer` with a service-owned deadline and an explicit `stopping` state.
  - Priority P1; Status Implemented / static; `RouterService` schedules the deadline on its main handler, enqueues the native stop on its worker, and `DaemonWrapper` publishes `State.stopping` before native teardown. `android/tools/java25-probe/check-config.sh` and `UiFormatTest` guard the contract; Gradle/device execution pending.
- [x] **[AND-017]** Establish English-only Android resources and remove localization plumbing.
  - Priority P1; Status Dropped (superseded by I18N-001/002); the English-only decision was superseded by `I18N-001`/`I18N-002`. The old English-only catalogs, guard and device test are replaced by en/es/ru/zh-CN resources and the locale policy guard; do not reactivate the old policy.

- [ ] **[AND-016]** Complete the Material 3 GUI/navigation/accessibility/tablet redesign and lifecycle-efficient polling.
  - Priority P1; Status Implemented / static; branded toolbar/rail, detail Up/back state, dashboard quick actions, foreground-gated service observation and snapshot deduplication, `layout-w600dp` rail, heading/live-region fixes, wrapping navigation and backup/Recents hardening are prepared. The second UI pass adds a tinted toolbar mark, a service-disconnected banner with Retry, `Connections` navigation, lifecycle-based control capabilities, unknown-status guards, a capped/centred tablet content width, a determinate graceful-stop bar, Logs empty-state crash fix/debounce/summary, a dashed upload chart series, 15-second rates and `setTextIfChanged`. `MainActivityNavigationTest` now opens Logs and asserts the empty-state text. Pending lint/unit/device and TalkBack/font-scale/split-screen validation.

## I. OpenBSD

- [x] **[OBSD-001]** Preserve pledge/unveil and add TUI socket path without new promises.
  - Status Implemented / validation pending.
- [ ] **[OBSD-002]** Validate pledge/unveil with non-default user/datadir and TUI socket.
  - Priority P0; Status Blocked on OpenBSD environment; static UnixDaemon/pidfile hardening implemented.
- [ ] **[OBSD-003]** Re-test SSU2 MTU discovery and IPv4/IPv6 on OpenBSD.
  - Priority P0; Status Pending.
- [ ] **[OBSD-004]** Validate LibreSSL build (no PQ assumptions) and port recipe.
  - Priority P0; Status Pending.
- [x] **[OBSD-005]** Add the OpenBSD rc.d service script and login class from `wip-openbsd-ports` to `contrib/openbsd`.
  - Priority P1; Status Implemented / runtime validation in CI; `i2pd.rc`, `i2pd.login`; `rcctl` instructions documented.

## J. Attribution, CI and governance

- [x] **[GOV-001]** Remove obsolete personal author/maintainer credits while preserving copyright/license notices.
  - Status Implemented / static; `docs/attribution-audit.md`; personal PPA/donation/team and endorsement references removed. Debian/RPM `Maintainer` and changelog contacts are retained because package metadata requires a responsible address; they are not presented as product credits.
- [x] **[GOV-002]** Keep build/test/package GitHub Actions manual-only (`workflow_dispatch`).
  - Status Implemented; all workflows, including the compile-free agent-maintenance gate, are manual-only with no automatic pull-request exception.
- [ ] **[GOV-003]** Update CI to OpenJDK 25 for Android and add app/tool/docs checks when runnable.
  - Priority P1; Status Implemented / static; the Android job now wires the Java 25 guard, `:i2pd:testDebugUnitTest`, `:i2pd:lintDebug`, the native arm64 link and an arm64 debug APK build. Instrumentation remains device-only; current uncommitted changes are not published.
- [ ] **[GOV-004]** Re-run manual CI on Linux/OpenBSD/Windows/Android and record results.
  - Priority P0; Status Baseline recorded / pending rerun; see `CI-010` for the latest published-revision dispatch evidence. Historical `main@800c8627` runs validated only that baseline and do not cover the current uncommitted fixes.
- [ ] **[GOV-005]** Keep `TODO.md`, `ROADMAP.md`, `PROGRESS.md` current after each work cycle.
  - Priority P0; Status In progress.
- [x] **[GOV-006]** Run zizmor and yamllint on `.github/workflows`; pin actions to commit SHAs, disable checkout credential persistence and add `.yamllint.yml`.
  - Priority P0; Status Implemented; zizmor reports no findings (5 suppressed); yamllint clean. CI triggers remain manual-only.
- [ ] **[GOV-007]** Establish reusable Agent Skills for the project's subsystem workflows.
  - Priority P1; Status Implemented / static; `.agents/skills/` contains the README index plus 20 skills: 19 subsystem skills (`cpp23`, `memory-security`, `i2p-interop`, `cryptography`, `privsep`, `openbsd`, `linux-windows`, `portability`, `torrent`, `tui`, `android`, `i18n`, `build`, `packaging`, `tooling`, `release`, `upstream`, `ci`, `documentation`) plus the coordination skill `agent-coordination`, with single-line frontmatter, precise activation/exclusion descriptions, `Known issues and decisions`, `Do not` policy pointers, coordinator-owned tracking language and at least one licensed `references/` checklist. `openi2pd-tooling` includes `references/perl-inventory.md`; no separate Perl/IPC skill was added because it would duplicate tooling/privsep/platform ownership.
  - Files: `.agents/skills/**`, `AGENTS.md`, `TODO.md`, `ROADMAP.md`, `PROGRESS.md`, `tests/check-agent-skills.cmake`, `tests/CMakeLists.txt`, `docs/testing.md`.
  - Acceptance: exact README/expected-skill inventory; names match directories; descriptions are unique, bounded and activation-specific; required sections include `Known issues and decisions`, `Do not` and `References`; references are linked and licensed; skills link to global policy instead of duplicating it; no skill authorizes local builds/tests or coordinator-only tracking edits.
  - Validation: `agent-skills-static` passed locally as a compile-free source check; docs-link/branding checks, CTest execution and manual CI remain pending. No skill was executed and no build/test/workflow was run.
- [ ] **[GOV-008]** Keep the permanent agent knowledge base, its technical docs and compile-free checks in lockstep.
  - Priority P1; Status Implemented / static; pending CI. `AGENTS.md` now has a permanent `Agent Knowledge Maintenance` rule requiring every significant change to review AGENTS, the owning skills, TODO/ROADMAP/PROGRESS and technical docs. Every skill has a `Known issues and decisions` section enforced by `agent-skills-static`; `language-modernization-static` pins the policy phrases, language levels, availability matrix and named modernization seams.
  - Files: `AGENTS.md`, `.agents/skills/**`, `tests/check-agent-skills.cmake`, `tests/check-language-modernization.cmake`, `docs/cpp23-migration.md`, `docs/android-java25.md`, `docs/testing.md`, `docs/ci.md`.
  - Acceptance: no task is marked complete without a knowledge-impact review; required skill sections and policy/seam phrases remain coherent; historical local-run evidence is labelled; shared edits stay coordinator-owned.
  - Validation: static source/link inspection and the two compile-free CMake checks only; no compiler, CTest, Gradle, validator or workflow run exists for this row.
- [x] **[GOV-009]** Re-synchronize `AGENTS.md` and every Skill with the 2026-10-26 tree and make non-duplication permanent.
  - Priority P1; Status Implemented / static; Pending CI tests. Six read-only audits covered skills inventory, C++23/crypto/interop, IPC/platform, torrent/Android/i18n and build/CI/tooling/packaging. Corrections cover protocol v5/`Pong` receiver semantics, the log-fd sink, `WorkerHello`, the NTCP2 two-column padding table, SSU2 fragment caps, the 15-fuzzer/corpus inventory, sanitizer matrix, CTest registration, service stop budgets, Debian/OpenBSD payload rules, Android bridge/SAF/API facts, i18n plural arity, torrent/`TORRENT-ADD-FILE` boundary, and upstream pin scope. `AGENTS.md` now states that skills must link the single policy owner instead of duplicating it, and `check-agent-skills.cmake` pins that rule; a stale count in `TODO.md`/`ROADMAP.md` was corrected.
  - Files: `AGENTS.md`, `.agents/skills/**`, `TODO.md`, `ROADMAP.md`, `PROGRESS.md`, `tests/check-agent-skills.cmake`, `docs/testing.md`.
  - Acceptance: no normative rule is restated in a skill; every changed skill fact matches code/tests; counts/pins/status agree across AGENTS, docs and tracking; only compile-free checks run.
  - Validation: `cmake -P tests/check-agent-skills.cmake`, `cmake -P tests/check-language-modernization.cmake`, `perl i18n/check-i18n-catalogs.pl` and `git diff --check` only; no compiler, CTest, Gradle, device, package or workflow dispatch.
- [x] **[GOV-011]** Establish strict sequential-prompt, parallel-subagent and mandatory synchronization coordination policy.
  - Priority P0; Status Implemented / static; Pending CI tests. Added the permanent `## Sequential prompt execution and subagent coordination` policy to `AGENTS.md`, created the `openi2pd-agent-coordination` skill and licensed operational reference, aligned existing skills to link the single policy owner and removed duplicated Git/tracking boilerplate, updated the README inventory and `expected_skills`/validator pins, and recorded the change in documentation/tracking. Local compile-free checks passed; manual `agent-maintenance.yml` validation remains pending. No functional project code changed.
  - Files: `AGENTS.md`, `.agents/skills/README.md`, `.agents/skills/openi2pd-agent-coordination/**`, existing `.agents/skills/openi2pd-*/SKILL.md`, `tests/check-agent-skills.cmake`, `.agent-knowledge-validator.toml`, `docs/testing.md`, `TODO.md`, `ROADMAP.md`, `PROGRESS.md`.

## K. Rebranding and identity

- [x] **[REBRAND-000]** Audit brand/identity references and create `docs/REBRANDING.md`.
  - Status Implemented; static classification complete.
- [x] **[REBRAND-001]** Rename Android applicationId/namespace and update JNI/package references.
  - Status Validated by CI on `4984bc2bf` for the current `applicationId "dev.uhden.i2pd"` and namespace `dev.uhden.i2pd.router` (historical namespace `org.openi2pd.router` superseded by `010c05c5b`); upgrade from older application IDs remains pending. Android build, JVM tests, Lint and API 29 UI passed in run 51176338356.
- [x] **[REBRAND-002]** Replace legacy visual identity with neutral placeholder icons; remove old screenshots/logo references.
  - Status Implemented; PNG/ICO/vector generated; dynamic rendering not checked.
- [x] **[REBRAND-003]** Remove personal upstream install/donation/team links from Android/docs.
  - Status Implemented.
- [x] **[REBRAND-004]** Update systemd description and evaluate the `open-i2pd.service` alias.
  - Status Implemented; the description uses `openi2pd router`. The temporary alias was removed because no package installed or migrated it; the technical `i2pd.service` filename is retained.
- [ ] **[REBRAND-005]** Decide and implement executable rename (`i2pd` → `open-i2pd`) with compatibility symlink/wrapper.
  - Priority P1; Status Pending; requires packaging/script migration.
- [ ] **[REBRAND-006]** Add dual-read migration for `i2pd.conf` and data directories.
  - Priority P1; Status Pending; affects daemon FS/config, OpenBSD unveil, Android assets.
- [ ] **[REBRAND-007]** Rename Debian/RPM package identities with Provides/Replaces and migration.
  - Priority P2; Status Pending; packaging tests required.
- [x] **[REBRAND-008]** Replace placeholder icon with a defined project identity when supplied.
  - Priority P3; Status Implemented via BRAND-001..004; visual/device validation pending.
- [ ] **[REBRAND-009]** Add Android migration from old applicationId/data directory.
  - Priority P1; Status Pending; requires device test.
- [ ] **[REBRAND-010]** Scan built binaries/APKs for residual brand strings.
  - Priority P2; Status Blocked on builds.

## M. Privilege separation (multiprocess)

- [x] **[PRIVSEP-001]** Audit current process capabilities and document gaps.
  - Status Implemented; `docs/security/privilege-separation.md`, `process-capabilities.md`.
- [x] **[PRIVSEP-002]** Implement versioned, bounded internal IPC framing and channel (AF_UNIX/SOCK_SEQPACKET, peer UID, CLOEXEC).
  - Status Implemented / static hardening; protocol v2 adds the typed `Error` message and shared endpoint allowlist while still accepting v1 frames. Bindings and framing retest pending CI.
- [x] **[PRIVSEP-003]** Implement spawned log worker with structured records and OpenBSD pledge/unveil policy.
  - Status Implemented; live Linux test confirmed core had no log fd and worker had the only log write fd; write/flush/duplicate/NUL hardening added.
- [x] **[PRIVSEP-004]** Add `--privsep-worker` exec entry point and parent spawn/configure/shutdown.
  - Status Implemented / static hardening; `test-privsep-log` prepared; bounded in-process restart monitor added.
- [ ] **[PRIVSEP-005]** Add dedicated supervisor process with pidfd/waitpid, restart backoff and channel policy.
  - Priority P0; Status Implemented / static, CI pending; a separate supervisor process owns the log worker, forwards `ConfigureLog`/`LogRecord`, and restarts it with 250 ms exponential backoff capped at 30 s, eight consecutive attempts and a 60 s stable-period reset. Exhaustion is fatal and the core's logger queue is bounded. On Linux the log supervisor drops capabilities, sets no-new-privileges and restricts new sockets to AF_UNIX. Each child applies the narrower role policy. Outside the OpenBSD runtime sandbox the core can replace a dead supervisor; under that sandbox it cannot. OpenBSD consumes pre-pledge storage reservations by root identity. The on-demand storage broker is disabled. Router storage and network/crypto workers are not yet under a single supervisor; fork/restart/sandbox dynamic tests pending.
- [ ] **[PRIVSEP-006]** Implement storage worker with typed allowlisted operations; migrate netDb/profiles/keys persistence.
  - Priority P0; Status In progress / static, CI pending; `router-storage` (four fixed router files), opt-in data-storage (`privsep.artifacts`) and torrent payload/state workers exist with typed bounded requests and no network capability. Some netDb/profile/address-book/destination-key paths remain in the core, and the core still combines other sockets with persistent writes; not global separation.
- [ ] **[PRIVSEP-007]** Implement network worker owning NTCP2/SSU2 sockets; core must lose direct network access.
  - Priority P0; Status Pending; state-machine ownership and nonce safety must be designed first.
- [ ] **[PRIVSEP-008]** Implement crypto worker/key handles for long-term operations, or document the boundary if latency makes it non-viable.
  - Priority P1; Status Pending.
- [ ] **[PRIVSEP-009]** Add per-process OpenBSD pledge/unveil policies for storage/network/core/crypto/supervisor.
  - Priority P0; Status Implemented / static for supervisor/log and role policy builder; storage/network/crypto/admin backends and core migration remain pending. See OPENBSD-SBX-4/5.
- [ ] **[PRIVSEP-010]** Add Linux seccomp/Landlock/namespaces/pidfd/cgroup limits and negative capability tests.
  - Priority P1; Status Implemented / static, CI pending; the log/storage/network role profiles include capability/bounding-set drop, Landlock, AF_INET-vs-AF_UNIX seccomp, optional net namespace and cgroup v2 helpers. The log worker applies its full profile; the log supervisor applies `ApplyLinuxSupervisorSandbox` (no-new-privileges, capability drop and AF_UNIX filtering) and retains its launch and reaping authority. `test-privsep-linux-sandbox` now covers the supervisor bootstrap and delegated socket capability. Router/torrent/data storage workers use the storage or role profiles, and opt-in Linux direct SSU2/NTCP2 and restricted signer/reseed-verifier workers exist; remaining sockets/persistence stay in the core and runtime validation remains pending.
- [ ] **[PRIVSEP-011]** Implement Windows ncalrpc/Named Pipes/Restricted token backend.
  - Priority P2; Status Implemented / static for worker message-mode pipes, protected DACL, peer SID/session checks, restricted token/Job Object and mitigation creation; AppContainer/LPAC and worker/supervisor daemon integration remain pending. No live Windows credential test.
- [ ] **[PRIVSEP-012]** Define Android process/UID limitations and migration.
  - Priority P2; Status In progress / static; the Android service remains same-process and non-exported, with no raw JNI or storage exposed to UI. The Android JNI CMake graph deliberately does not build `i2pd_privsep`; a separate `android:process`/AIDL router owner requires the native worker split and a new security/lifecycle review; not claimed.
- [ ] **[PRIVSEP-013]** Add IPC fuzzing, queue saturation, malformed message, descriptor-transfer and restart tests.
  - Priority P1; Status Implemented / static; malformed/EOF/restart, descriptor-transfer, missing-credential, ancillary-data and queue-pressure cases are in `test-privsep-linux-ipc`/`test-privsep-log`; `test-log-lifecycle` checks the bounded 8192-record logger queue/drop counter. `RunWorker` now requires the channel at fd 3 so it cannot alias inherited root fd 4. New `test-privsep-protocol`/`test-privsep-linux-ipc` cases cover typed errors, operation allowlists, empty records and adopted-fd rejection; OpenBSD/Windows cases cover buffered imsg frames and oversized pipes. Linux sanitizer execution pending.
- [ ] **[PRIVSEP-014]** Enforce no silent fallback on OpenBSD and remove the monolithic path for enabled privsep.
  - Priority P0; Status Pending.
- [ ] **[PRIVSEP-015]** Consolidate typed/versioned IPC contracts, authorization, backpressure and recovery.
  - Priority P0; Status Implemented / static, CI pending; protocol v2/minimum v1, typed `Error` replies, shared `AllowsOperation` role allowlist, fallible bounded path encoders, configure/readiness Ping/Pong handshake, monotonic storage request IDs, non-fatal broker capacity/path errors, validated adopted channels, zero-length-record handling, imsg buffered-frame draining, and Windows oversized-message/PID-session binding. Residual: full cross-process channel error taxonomy, automatic client reconnect, explicit transactional cancellation IDs and Windows daemon wiring remain pending.
- [ ] **[PRIVSEP-016]** Harden the Linux AF_UNIX/seqpacket, seccomp and descriptor boundary.
  - Priority P0; Status Implemented / static, CI pending; AF_UNIX domain/listening checks and SO_PASSCRED activation on adopted channels; credential and empty-record flood checks; seccomp denials for process_vm_*, kcmp, pidfd_open/send_signal, open/name_to_handle_at, userfaultfd, bpf and perf_event_open; PR_SET_NO_NEW_PRIVS before exec; wider close() fallback ceiling; inherited stdio socket cleanup; Linux dev/inode storage-root binding; Linux rejection of the OpenBSD-only inherited-root roles. Residual: kill/tgkill self-filtering, forwarded-worker PID binding, cgroup.kill and full descriptor classification. Deferred child ownership is tracked under PRIVSEP-017.
- [ ] **[PRIVSEP-017]** Complete Linux pidfd, cgroup and stop-budget recovery.
  - Priority P1; Status Partially implemented / static; Pending CI compilation; Pending CI tests. Pre-fork capacity reservations, a 64-slot deferred-reap registry, retained PID/pidfd through destructor/move/Disown, bounded stop and nonblocking daemon/supervisor drains are implemented. Forwarded-worker pidfd/kqueue sets, opt-in cgroup v2 limits and cgroup.kill remain Pending. Kernel floors/fallbacks are documented in `docs/security/process-capabilities.md`; no real uninterruptible-child or cgroup validation.

## ID registry and aliases

The project keeps the historical stable IDs to avoid losing traceability. The
requested subsystem prefixes map as follows; new work uses the requested prefix
when there is no older ID.

| Requested | Existing / meaning |
|---|---|
| `ARCH-*` | Architecture/coordinator tasks; see `ARCH-001..` below |
| `CPP-*` | existing C++23 tasks |
| `SEC-*` | existing memory/security tasks |
| `I2P-*` | alias of existing `NET-*` |
| `IPC-*` | existing `PRIVSEP-*` plus `TORRENT-IPC-*` |
| `OBSD-*` | existing OpenBSD tasks |
| `LINUX-*` | new Linux-specific tasks (see below) |
| `WIN-*` | new Windows-specific tasks (see below) |
| `BUILD-*` | existing build tasks |
| `TUI-*` | existing TUI/Torrent TUI tasks |
| `TORRENT-*` | existing torrent tasks (`TORRENT-TUI-*`/`TORRENT-IPC-*`/`TORRENT-SEC-*`) |
| `PERL-*` | existing Perl tasks (`PERL-SEC-*`) |
| `ANDROID-*` | alias of existing `AND-*` |
| `TOOLS-*` | alias of existing `TOOL-*` |
| `DOCS-*` | alias of existing `DOC-*` |
| `FW-*` | alias of existing `FIREWALL-*` |
| `BRAND-*` | alias of existing `REBRAND-*` |
| `LEGAL-*` | new license/provenance tasks (see below) |
| `CI-*` | CI follow-up tasks (section P); `GOV-*` is governance |
| `TEST-*` | existing tests plus new tasks |

## P. CI follow-up from the first manual runs

- [ ] **[CI-002]** Re-run Linux/Android, Windows and OpenBSD workflows after the portability fixes.
  - Priority P0; Status Baseline runs on published `main@800c8627`: `39160538632` failed in `test-privsep-protocol.cpp` (old `PayloadWriter::U64` name) and Android (`UnixDaemon.cpp` compiled against `DaemonAndroid`); `39160543186` failed in `privsep/Worker.cpp` (`getexecname()` undeclared on OpenBSD). The working tree renames the test codec calls, builds only `i2pd_jni` on Android with `WITH_BINARY=OFF`, and includes OpenBSD `<stdlib.h>`. These corrections are uncommitted and are not represented in the published runs. Windows run `39160540886` MSYS2 failed because the old selected-target build omitted `routerinfo` (tools smoke) and the DACL test used an `OW` ACE; the working tree builds all targets and uses the process SID. Windows MSVC failed to find the VS 2022 generator; the job is now pinned to `windows-2022`. The 2026-10-19 dispatches against the same published revision reproduced the Linux/Android, OpenBSD and Windows MSYS2/MSVC generator failures (`39189489953`, `39189495752`, `39189492769`); corrected-revision reruns remain blocked until publication.
- [ ] **[CI-003]** Android vcpkg/CMake: install `boost-json`/`boost-url`/`miniupnpc`, chainload the NDK CMake toolchain and verify the ARM64 JNI shared-library link with `WITH_UPNP=ON`.
  - Priority P0; Status Implemented / static; current published baseline is being rerun. Gradle APK/unit/Lint wiring is pending a published revision.
- [ ] **[CI-004]** Stabilize `i2pdctl` tests: raw B/s formatting and full ANSI/CSI stripping from OpenSSL diagnostics.
  - Priority P0; Status Implemented / static in the working tree; current published baseline rerun will determine whether the historical failures persist. No local test execution.
- [ ] **[CI-005]** Windows tools link `mswsock`/`ws2_32` through libi2pd for AcceptEx/GetAcceptExSockaddrs.
  - Priority P0; Status Implemented / static; explicit `mswsock`/`ws2_32` links were added to every Windows tool/test consumer and the router, not only the static-library interface. The published baseline's `tools-smoke` failed only because the old selected-target workflow did not build `routerinfo`; the working full build does. Windows CI pending.
- [ ] **[CI-006]** OpenBSD `Protocol.h` U64 name collides with OpenSSL `sha.h` macro; rename the codec method.
  - Priority P0; Status Implemented / static; all codec methods are renamed to `WriteU8/WriteU16/WriteU32/WriteU64BE/WriteString` and `ReadU8/...` to avoid OpenBSD/LibreSSL macro/type collisions. Wire format unchanged. OpenBSD CI pending.
- [ ] **[CI-007]** Add ASan/UBSan/TSan, fuzzing, interoperability and full-platform CTest jobs.
  - Priority P0; Status Implemented / static; Linux GCC+Clang full CTest with a per-label inventory check, full Windows MSYS2 CTest, OpenBSD CTest, Android Gradle unit/Lint/APK plus CTest Android static checks, pinned-Java fixture validation, ASan+UBSan, TSan and a separate manual fuzz workflow are prepared. Linux/OpenBSD platform tests are registered only on their host, and `WITH_FUZZERS=ON` adds optional `ctest -L fuzz` smoke entries. All workflows remain `workflow_dispatch`-only. Dynamic execution pending a published revision.
- [ ] **[CI-008]** Fix Windows named-pipe DACL primitive after the published baseline failed before the round trip.
  - Priority P0; Status Implemented / static; `test-tui-win32-pipe` now derives the current process SID and builds the same protected DACL as `TuiServerWin32` instead of relying on the `OW` owner-rights ACE. Windows CI pending.
- [ ] **[CI-009]** Pin the MSVC job to a runner image that provides the documented Visual Studio 2022 generator.
  - Priority P0; Status Implemented / static; the published `windows-latest` baseline could not find VS 2022, so the job now uses `windows-2022`. MSVC compile/test/install execution pending.
- [ ] **[CI-010]** Publish the expanded CTest/workflow matrix and dispatch it without attributing old results.
  - Priority P0; Status remote baseline dispatched on `main@284544a5256043755b197f61e42aee56dbf65032`: Linux/Android `39688898520`, Windows `39688906891`, OpenBSD `39688913964`, Fuzzing `39688921868`, Packaging `39688929467`. Interop and service contracts passed; Linux GCC/Clang, Android, TSan/ASan, OpenBSD, Windows MSYS2/MSVC, Fuzzing and Debian packaging hit the published `libi2pd/Transports.cpp:693` parse error. The local worktree contains a different, uncommitted `ConnectToPeer` implementation and must not be credited with those results. Publish a corrected revision before rerunning.
- [ ] **[CI-011]** Repair the Android locale guard's Chinese plural categories.
  - Priority P0; Status Implemented / static; run `41226171242`, Android job `124610663799`, commit `abe09136c84d1a4df487306dad6a7eb8e2034806` failed before Gradle because the guard required `one` in four `zh-CN` plurals. The catalog correctly uses Android's `other` category only; the checker and its isolated regression fixture now encode that rule. Locale and i18n static checks pass; the fixture awaits CI execution. Rerun the manual Android workflow on a revision containing this fix. Do not attribute the old run to current code.

## Q. openi2pd visual identity

- [ ] **[BRAND-001]** Reconstruct the supplied logo as real vector geometry: full lockup, standalone symbol and horizontal lockup; preserve the original PNG as reference.
  - Priority P0; Status Implemented / static; `assets/branding/logo.svg`, `symbol.svg`, `logo-horizontal.svg`; visual review pending.
- [ ] **[BRAND-002]** Produce light, dark and monochrome variants plus PNG rasterizations; verify transparency, no embedded raster and no runtime font dependency.
  - Priority P0; Status Implemented / static; SVG XML parse clean; rendered PNG review pending.
- [ ] **[BRAND-003]** Establish one canonical color source with light/dark semantic tokens, error/warning/success, selection/focus/disabled and contrast checks.
  - Priority P0; Status Implemented / static; `assets/branding/colors.md` is the single source for core and semantic light/dark tokens, with WCAG ratios and explicit Android/TUI/CSS/HTTP-proxy/docs/icon mappings. `docs/assets/branding/colors.md` is an exact mirror. `tools/scripts/validate-branding.pl` rejects platform, SVG and brand-vector hex values absent from the canonical file, and validates derived docs/Android/Windows/packaging icon dimensions. Perl check passes; dynamic rendering checks pending.
- [ ] **[BRAND-004]** Replace Android legacy icons, add adaptive/launcher/splash resources and map Material 3 light/dark theme to the official palette.
  - Priority P0; Status Implemented / static; adaptive foreground/monochrome, legacy mipmaps, in-app marks and splash resources derive from the official symbol; the validator checks their dimensions and brand-vector fills. APK/AAPT2/Lint/device validation pending.
- [ ] **[BRAND-005]** Add a centralized ncurses theme with 8/16/256-color and monochrome fallbacks; no raw ANSI or bitmap logo dependency.
  - Priority P1; Status Implemented / static; TUI agent completed; terminal matrix validation pending.
- [ ] **[BRAND-006]** Integrate logo/naming into README, MkDocs, installation/build/Android/TUI/tools/security docs using relative asset paths.
  - Priority P1; Status Implemented / static; branding/navigation and palette references are integrated; inherited I2PD Browser promotion, personal Monero-node guidance, upstream documentation links in visible tool/config output, obsolete GNU Make cross-compilation instructions and the upstream wiki promotion were removed or replaced. `perl tools/scripts/check-doc-links.pl` reports 100 Markdown files and anchor targets OK, and `perl tools/scripts/validate-branding.pl` passes; MkDocs visual/build pending.
- [ ] **[BRAND-007]** Update desktop, Windows, Android, CMake and package icon/install metadata without changing protocol or data identifiers.
  - Priority P1; Status Implemented / static; desktop icon, Windows ICO/resource metadata, docs header/favicon, 256px packaging icon and Android launcher resources are derived from the official masters; dimensions and exact mirror/copy checks are in `validate-branding.pl`. Windows/CMake/desktop runtime validation pending.
- [ ] **[BRAND-008]** Remove obsolete inherited logos/icons only after replacement; preserve copyright, license, attribution, provenance and protocol diagrams.
  - Priority P0; Status Implemented / static; obsolete logos/icons remain replaced; user-visible inherited names were removed from the TUI torrent hint, Android log defaults, Windows firewall rule display name, AppArmor example comment, `--version`/help output, Windows error titles, the HTTP proxy information page and tool/config links. The Android UPnP default is intentionally product behaviour, not inherited branding: it is enabled by default with MiniUPnPc, a Settings toggle and the Android 17 local-network permission. Protocol names, `i2pd` executable/service/config/data identifiers and upstream-derived copyright/license notices are intentionally preserved. Security/review pass pending.
- [ ] **[BRAND-009]** Validate SVG/XML, no embedded rasters, transparent/light/dark rendering, small-size legibility, color consistency, Android/TUI capability and packaging references.
  - Priority P0; Status Static checks passed (SVG/XML, no raster, exact master/mirror/copy hashes, PNG/ICO/mipmap dimensions, contrast, docs links, palette-to-platform consistency, desktop validation); dynamic visual/device, MkDocs publication, APK/Lint, Windows installer and TUI terminal-matrix checks required.
- [ ] **[BRAND-010]** Legal/provenance audit for the supplied logo and generated assets; do not claim ownership beyond the project’s rights.
  - Priority P0; Status Pending; preserve upstream notices; document source provenance.
- [ ] **[BRAND-011]** Final cross-component consistency audit; keep the integration open until Android, TUI, docs, packaging and legacy cleanup use the same identity.
  - Priority P0; Status In progress / static; the Android, TUI, docs, tool and packaging surfaces use the same openi2pd mark, palette and visible naming. The static palette/link/branding checks pass. Remaining work is dynamic visual/device validation, MkDocs publication and CI compilation; no completion claim before those runs.

## L. Architecture and cross-platform follow-up

- [ ] **[ARCH-001]** Keep the shared-interface ownership map current for `RouterContext`, transport APIs, crypto APIs, `TuiProtocol`, `privsep/Protocol`, JNI and CMake.
  - Priority P0; Status In progress; coordinator owns integration; no unilateral API changes.
- [ ] **[ARCH-002]** Reconcile documented target architecture with actual process/worker implementation; remove claims of completed separation.
  - Priority P0; Status In progress; `docs/security/privilege-separation.md`, `docs/architecture.md`.
- [ ] **[ARCH-003]** Define typed storage-worker operations and ownership before migrating netDb/profile/keys persistence.
  - Priority P0; Status In progress / static; fixed-name router persistence and opt-in torrent payload/state workers use bounded typed operations. netDb/profile/address-book/destination-key operations and core write-capability removal remain pending; depends PRIVSEP-006.
- [ ] **[LINUX-001]** Add seccomp-BPF/Landlock/capability/cgroup policy for workers with negative tests.
  - Priority P0; Status Implemented / static, CI pending; per-role Linux profiles cover AF_INET/AF_INET6 vs AF_UNIX socket filters, Landlock write paths, capability/ambient/bounding-set drop, optional network namespace and cgroup v2 limits. The log worker applies the full profile; the supervisor uses capability-only bootstrap because inherited restrictions would break exec'ed storage/network children. `test-privsep-linux-sandbox` covers storage socketpair/no-capability, log AF_UNIX and supervisor bootstrap delegation. Router/torrent/data storage use their profiles, and opt-in Linux SSU2/NTCP2 network and signer roles exist statically; remaining sockets/persistence stay in the core. No local Linux execution.
- [ ] **[LINUX-002]** Validate peer credentials, pidfd, close_range and SOCK_SEQPACKET behavior on current Linux.
  - Priority P1; Status Partially implemented / static; `SO_PEERCRED`/`SCM_CREDENTIALS`/`SCM_RIGHTS` tests exist and `pidfd_send_signal` is used when available. Cross-UID and current-kernel execution remain pending.
- [ ] **[WIN-001]** Implement ncalrpc/Named Pipes worker transport with DACL, restricted token/AppContainer and Job Objects.
  - Priority P1; Status Implemented / static, CI pending; `WindowsIpc` adds message-mode local pipes, protected user/SYSTEM DACL, peer token SID/session checks, operation allowlist, restricted token, Job Object and mitigation-attribute spawning, and no handle inheritance. AppContainer/LPAC is probed but fails closed when requested. `test-privsep-windows-ipc` covers DACL/round trip/malformed/recovery/token/job. Daemon worker integration and cross-user/service tests pending.
- [ ] **[WIN-002]** Add Windows negative IPC/credential and firewall validation.
  - Priority P1; Status Pending; requires a second user/service account and a live Windows host.
- [ ] **[WIN-003]** Harden Windows pipe authentication/lifecycle and overlapped I/O.
  - Priority P0; Status Implemented / static, CI pending; canceled overlapped operations are drained before release; timeouts/malformed frames close the channel; rejected peers re-arm the listener; `ConnectBound` authenticates server PID/session; `MakeRandomPipeName` uses BCryptGenRandom; job UI/exception limits added. Tests extended; no Windows run.
- [ ] **[WIN-004]** Complete Windows token/AppContainer/LPAC enforcement.
  - Priority P0; Status In progress / static; all parent privileges are deleted and LUA_TOKEN is used for elevated parents. Restricting SID/integrity level/default DACL, functional `CreateAppContainerToken`/LPAC probing, capability SIDs, pipe mandatory label and role-specific filesystem/network ACLs remain pending.
- [ ] **[WIN-005]** Implement Windows worker entry/supervision and daemon wiring.
  - Priority P0; Status Pending; `--privsep-worker` is not dispatched on Windows, `RunWorker` is an unreachable failing stub, and no supervisor/restart owner exists. AppContainer storage/network roles must not be advertised until this and WIN-004 are complete. No Windows runtime evidence.
- [x] **[TOOL-009]** Make the tool CLI and binary I/O portable across POSIX and MSVC.
  - Priority P0; Status Implemented / static; `tools/common/getopt.{h,cpp}` supplies getopt/getopt_long on Windows while Unix keeps the system parser; `i2pbase64` now uses C++ streams with binary stdio on Windows. CLI spellings are unchanged. Pending Windows CI.
- [x] **[TOOLS-007]** Continue tool security/regression audit after `famtool`/`keyinfo`/`autoconf_i2pd`; include address/offline-key tools.
  - Priority P1; Status Implemented / static; stdin/path bounds, private output permissions, secret-buffer wiping, `b33address`/offline-key/autoconf regressions and upstream provenance checks are in place. Dynamic sanitizer/Windows permission runs remain pending.
- [ ] **[TOOL-008]** Add a dedicated `test-vain` target if the pure base32/nonce helpers are factored out; current coverage is CLI/negative paths only.
  - Priority P2; Status Pending; requires coordinator CMake change.
- [ ] **[TOOL-010]** Modernize tool CLI/key/config contracts and remove duplicated crypto/file handling.
  - Priority P1; Status implemented by static analysis; `autoconf_i2pd` no longer emits the removed `[http] lang` section, keygen refuses unavailable/fallback signature generators instead of writing a mislabelled key, offline-key tools reject non-offline fallback results, `common/crypto.hpp` centralizes RAII, `LoadPrivateKeys` enforces exact consumption and wiping, routerinfo uses the bounded reader, and `x25519`/`b33address`/`verifyhost` reject unknown/invalid CLI surfaces. Pending CTest/Windows/OpenBSD execution.
- [ ] **[TOOL-011]** Install and inventory tool attribution fail-closed.
  - Priority P0; Status implemented by static analysis; the `Tools` component installs `LICENSE.i2pd-tools`, `perl-install-layout` checks all declared binaries and the notice, and `tools-inventory` treats a missing upstream manifest or unregistered top-level tool source as fatal. Pending packaging/install CI.
- [ ] **[TOOL-012]** Resolve legacy `-f` IPv6 family ambiguity and add a positive family/firewall fixture.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. IPv4 legacy fragments stay byte-identical; IPv6 rules explicitly select `ip6tables`. The non-installed `routerinfo-fixture` helper generates a signed public RouterInfo in the CI work directory using ephemeral in-memory keys, avoiding a checked-in binary/private key. `test-routerinfo-firewall` and positive `tools-smoke` checks cover `-6 -p`, legacy and explicit family selection. Native firewall syntax validation remains FW-008.
- [x] **[FIREWALL-010]** Harden backend attribution, validation and CLI failure reporting.
  - Priority P1; Status Implemented / static; Pending CI tests. nft output carries a validated rule comment, PF output a validated label, Windows output stable `-Name`/`-Group`, family and `-ErrorAction Stop`. nft table/chain names reject keywords, a leading `_` and hook names; `IsSelectedByFamily` fails closed on an unknown family; PF labels are limited to 64 bytes including NUL (overlong library tags are refused); Windows `-Name` preserves `~` from a base64 prefix. Special-purpose addresses (NAT64, 6to4, Teredo, discard, `3fff::/20`, benchmark/IETF/6to4-relay IPv4) are rejected while documentation fixtures stay allowed. Usage errors go to stderr, `--help` to stdout; the whole run is buffered and discarded on any input error, so no partial rules reach stdout; the 4096 budget counts emitted rules after family selection; a valid run with no selected endpoint reports it on stderr and exits 0. Unit and smoke tests pin exact Windows/nft/PF output, boundary addresses, injection, family filtering, usage streams and mixed valid/malformed input. Manual `nft -c`, `pfctl -nf`, `iptables-restore --test` and PowerShell `-WhatIf` execution remains pending (`FIREWALL-007`).
- [ ] **[FW-008]** Native syntax validation for iptables/nft/PF/PowerShell backends in CI or dedicated hosts.
  - Priority P1; Status Prepared / not executed; see `docs/tools/routerinfo.md` and `FIREWALL-007`.
- [x] **[DOCS-009]** Validate all Markdown links/MkDocs navigation after torrent/Perl/Android docs.
  - Priority P1; Status Static link check passed; MkDocs rendering deferred to CI.
- [ ] **[DOCS-010]** Maintain portable mdoc manual pages for `i2pd`, `i2pd-tui` and `i2pdctl`; validate with mandoc on Linux/OpenBSD.
  - Priority P1; Status Implemented / mandoc-validated; packaging/install runtime checks pending.
- [ ] **[DOCS-011]** Reconcile inherited docs, navigation, license metadata and build facts.
  - Priority P1; Status implemented by static analysis; CMake floor, Android torrent support, I2CP default, Yggdrasil example, AppArmor/IRC paths, FAQ torrent support, Windows/proxy branding, documentation license (BSD-3-Clause) and unsupported iOS/Qt/Haiku navigation were corrected. Added `docs-nav-static` for nav/theme assets, unlisted Markdown and HTML checks; manual MkDocs/link/branding runs remain pending.
- [ ] **[BRAND-012]** Complete light/dark and mirrored-asset brand parity.
  - Priority P1; Status implemented by static analysis; proxy information page has dark/error tokens, Android night resources include the launcher plate, palette labels and binary-validation wording are corrected, and the branding validator now hashes SVG/PNG/color mirrors fail-closed. Rendered icon/small-size/device checks remain pending.
- [ ] **[BRAND-011]** Complete executable/package/data-path migration decisions without breaking technical compatibility.
  - Priority P1; Status Pending; see REBRAND-005..007.
- [ ] **[LEGAL-001]** Audit new torrent/Perl/Android/CI files for required copyright, license and provenance notices.
  - Priority P0; Status In progress; preserve BSD-3-Clause and upstream notices.
- [x] **[LEGAL-002]** Use short `See the LICENSE...` reference headers in first-party source/config/script files; remove duplicated project copyright/SPDX boilerplate while retaining third-party notices.
  - Priority P0; Status Implemented / static; project headers normalized; legal/license texts, generated files, fixtures and third-party notices retained; no compiler/license-scanner run. Its original CC-marked project docs were subsequently relicensed under LEGAL-003.
- [x] **[LEGAL-003]** License all project-authored documentation under BSD-3-Clause.
  - Priority P0; Status Implemented / static; `docs/file-headers.md` and `docs/torrent/snark-compatibility.md` now declare BSD-3-Clause, Debian/RPM/container metadata agrees, and the project-wide license page, NOTICE, policies and static contract reflect the unified documentation license. The CC notice file remains absent. Pending manual CI checks; no legal scanner or packaging validation was run.
  - Files: `docs/{file-headers.md,torrent/snark-compatibility.md,about/license.md,attribution-audit.md}`, `NOTICE`, `debian/copyright`, package metadata, `AGENTS.md`, documentation/packaging skills and `tests/check-legal-metadata.cmake`.
- [ ] **[CI-001]** Keep build/test/package workflows and the agent-maintenance gate `workflow_dispatch`-only, actions SHA-pinned, checkout credentials disabled and workflow lint clean; there is no automatic PR exception.
  - Priority P0; Status Implemented; zizmor/yamllint clean; re-run after workflow edits.
- [x] **[CI-002]** Close the latest manual-run compile and packaging failures before the next dispatch.
  - Priority P0; Status Validated by CI on `79cf34a95` (2026-12-24): full default Linux/OpenSSL/OpenBSD/Windows/Android/Validation/Packaging/Arch/Artix/Fedora/Homebrew/reproducibility matrix passed; opt-in VM/enforcing lanes remain tracked below. Historical triage of `a2b8dc48` (`40381250464`, `40381278483`, `40381304032`, `40381324823`, `40381344546`) and `b9cbdaa8` (`40389733799`, `40389743711`, `40389753745`) plus six parallel subsystem reviews found and corrected: the missing `RequestLeaseSet` bind argument, garlic/SSU2/streaming/tunnel-pool/cache const or declaration mismatches, BOB's const socket peer check, Win32 token-enumerator shadowing and move-ctor order, the `size_t` torrent parser returns, `Mapping` assignment, the i18n capture reset, the invalid CMake escapes (`\[`, `\.`, `\0`), the stale documentation holder, the removed Alpine `miniupnpc-static` package, the stale `i2pdctl` diagnostic expectation, the Documentation-owned tools licence in `perl-install-layout`, the OpenBSD `imsg_get`/`imsgbuf_get` probe, `_GNU_SOURCE` for IPC credentials, direct standard/OpenSSL includes, `OPENSSL_PQ 0`, the undefined `AsyncUpstreamSockRead`, the NTCP2 SipHash provider parameter, the SSU2 PeerTest null guard, the `/tmp` artifact path and the Android status/internal-storage/reseed/dimension contracts.
  - Files: `libi2pd/{Crypto,Queue,Gost,Socks5,Transports,TransportSession,NetDbRequests,Blinding,util}.h`, `libi2pd/{Config,IdentMetrics,NTCP2,SSU2Session}.cpp`, `libi2pd_client/{BOB.cpp,TorrentsDHT.cpp,ClientContext.cpp,MatchedDestination.h,TorrentPayloadStorage.h,SOCKS.cpp,SOCKS.h}`, `daemon/I2PControlHandlers.h`, `privsep/{Channel,OpenBSDImsg,Supervisor,WindowsIpc}.cpp`, `i18n/check-i18n-catalogs.pl`, `tests/check-{build-system,legal-metadata,packaging}.cmake`, `tools/{CMakeLists.txt,test-perl-install.cmake,test-tools-cli.cmake,test-tools-inventory.cmake,tests/i2pdctl.t}`, `contrib/static/build-musl.sh`, `.github/workflows/packaging.yml`, `android/app/src/main/{cpp/i2pd_android.cpp,java/dev/uhden/i2pd/router/{DaemonWrapper.java,RouterStatusParser.java},res/values-w600dp/dimens.xml}`, `android/app/src/test/java/dev/uhden/i2pd/router/RouterStatusParserTest.java`, `docs/{static-build-audit.md,security/openbsd-validation.md}`.
  - Residual: Android SAF status on the UI thread, JNI state calls under the state monitor, unused data-directory JNI helpers, `TorrentsComments.h` guard asymmetry, `AcceptLocalControlPeer` template hazard and unaudited provider/ABI branches. The CMake `CURSES_INCLUDE_DIRS` concern is not a defect (module variable since CMake 3.1).
- [ ] **[CI-003]** Enforce continuous agent and skills synchronization on every repository change.
  - Priority P1; Status Implemented / static; Pending CI tests. `scripts/validate-agent-knowledge.pl` now implements the same substantive instruction/skill, heading/link and report contract with core Perl; semantic relevance remains a reviewer decision. The manual maintenance gate and manual validation use its Test::More suite. All 20 current skills retain maintenance-learning sections. Earlier Python-run evidence does not validate the Perl port; no branch protection changes were made.
  - Validation: local compile-free checks passed; the GitHub Actions workflow itself remains pending a future manual dispatch.

## CI-driven compile/link audit continuation

- [ ] **[BUILD-027]** Correct current compile, installed-component, Windows CTest, Android APK and Debian smoke failures reported on `b34b2e79`.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Exact-SHA runs: Linux/Android [40594540028](https://github.com/daviduhden/openi2pd/actions/runs/40594540028), Windows [40594544850](https://github.com/daviduhden/openi2pd/actions/runs/40594544850), OpenBSD [40594549892](https://github.com/daviduhden/openi2pd/actions/runs/40594549892), Fuzzing [40594555055](https://github.com/daviduhden/openi2pd/actions/runs/40594555055) and Packaging [40594560248](https://github.com/daviduhden/openi2pd/actions/runs/40594560248) ran SHA `b34b2e79546c929f1f5f788d4905b41c9a92d45d`. CE-031 qualifies the nested RouterInfo transport enum in the common test. CE-032 assigns archive/shared-library targets to the exported Libraries component; the artifact showed only `i2pd_privsep.a`, while the consumer expected `libi2pd.a`. CE-033 expects debhelper's actual `colors.md.gz`. CE-034 selects discovered Android app APKs by variant and archive contents, excludes instrumentation APKs, reuses the chosen debug artifact, stages APK outputs into a fixed artifact directory and prints paths on discovery failure; Android source compilation and APK assembly had succeeded, but package/DEX inspection did not run. CE-035 fixes the stable-period regression fixture; CE-036 refuses a duplicate WorkerHello after binding and permits a typed Error response.
  - Files: `tests/test-tunnelpool-test-timing.cpp`, `build/CMakeLists.txt`, `tests/check-build-system.cmake`, `privsep/WindowsIpc.{cpp,h}`, `tests/test-privsep-windows-supervisor.cpp`, `.github/workflows/{build,packaging}.yml`, `debian/tests/smoke`, `tests/check-packaging.cmake`, affected skills and CI inventory.
  - Validation: Fuzzing passed at the same SHA; corrections remain Pending CI compilation/consumer validation, Pending CI tests and Pending CI package/Android validation. MSVC built selected targets; its two failures were CTest assertions, not compiler errors. Compile-free CMake contracts passed except `check-build-system.cmake` initially rejected a wrapped explanatory marker; the comment was restored to its intended wording and the checker then passed. No local compiler, configure, CTest, Gradle or package build ran.

## N. BitTorrent native console and TUI

- [x] **[TORRENT-001]** Inventory all BitTorrent engine, RPC, web/JS, HTML/CSS, config, docs and tests; map every JS/RPC action to C++ behavior.
  - Priority P0; Status Implemented / static; no browser HTML/CSS/JS remains in the maintained tree; action mapping is recorded in `docs/torrent/console-matrix.md`. Pending CI/dynamic validation.
- [x] **[TORRENT-002]** Define typed snapshot/control interfaces in C++23, separate engine, sessions, persistence, control API and presentation.
  - Priority P0; Status Implemented / static; `TorrentsControl.*`, `TorrentsTunnel.*`, bounded service-thread snapshots. Pending CI.
- [x] **[TORRENT-003]** Implement torrent administration through the local TUI IPC, not HTTP/JSON-RPC or direct engine calls.
  - Priority P0; Status Implemented / static; typed `TORRENT-*` commands over the UID-gated local IPC. Pending CI.
- [x] **[TORRENT-004]** Add native ncursesw Torrents view with sortable/filterable table, selection, paging, resize and Unicode-safe long names.
  - Priority P0; Status Implemented / static; terminal resize/Unicode dynamic checks pending.
- [x] **[TORRENT-005]** Add details views for general/files/peers/trackers/session/DHT/errors.
  - Priority P0; Status Implemented / static; all engine-provided fields are bounded and surfaced; pending CI.
- [x] **[TORRENT-006]** Add `.torrent` file and magnet entry, start/pause/resume/stop, reannounce, remove, remove-with-files and explicit confirmations.
  - Priority P0; Status Implemented / static; `TORRENT-PAUSE`/`TORRENT-RESUME`
    are distinct typed commands (implemented by the engine stop/start paths),
    local path reads use the bounded storage service, and destructive delete
    requires typed confirmation.
- [x] **[TORRENT-007]** Integrate session/DHT statistics and rate/ETA formatting; update without blocking or unbounded redraw.
  - Priority P1; Status Implemented / static; pending terminal performance check.
- [x] **[TORRENT-008]** Remove torrent HTML/CSS/JS console and all enabling config/server code after parity mapping.
  - Priority P0; Status Implemented / static; no browser assets or web route remain; optional JSON-RPC retained separately.
- [ ] **[TORRENT-009]** Audit Transmission-compatible JSON-RPC: optional/off by default, loopback-only, auth, no wildcard CORS, bounded bodies, same validated operations, documented incompatibilities.
  - Priority P0; Status Implemented / static; dynamic RPC compatibility and auth tests pending.
- [x] **[TORRENT-010]** Preserve I2P-only torrent operation: no clearnet tracker/peer/DHT fallback, no public-IP advertisement, no unnecessary identifiers.
  - Priority P0; Status Implemented / static; the shared `IsI2PTrackerHost`
    check is applied in the tunnel constructor, `AddTracker` and
    `RequestTracker`; peer streams and datagram trackers resolve only
    AddressBook I2P destinations. Dynamic traffic capture is pending.
- [ ] **[TORRENT-011]** Prepare deterministic tests for control serialization, TUI actions, malformed requests, path/containment, parser bounds and RPC limits.
  - Priority P0; Status Partially implemented / static; bencode/TUI protocol
    (including pause/resume), tracker-host, lexical containment, torrent
    security and concurrency tests are prepared; control-service integration
    and live I2P traffic capture remain pending.
- [ ] **[TORRENT-012]** Evaluate advanced operations (file selection/priorities/queueing) against real engine support; implement only justified features.
  - Priority P2; Status Pending; do not advertise unsupported capabilities.
- [ ] **[TORRENT-IPC-001]** Define typed administrative torrent messages for future network/storage/core workers.
  - Priority P0; Status Implemented / validation pending; no HTTP dependency between TUI and engine.
- [ ] **[TORRENT-IPC-002]** Bound control queues and avoid large piece copies; snapshots only, no raw storage paths.
  - Priority P1; Status Partially implemented; per-request limits and bounded waits; queue/backpressure review pending.
- [ ] **[TORRENT-IPC-003]** Enforce network/storage separation for torrent workers (no process both connects externally and writes persistent data).
  - Priority P0; Status Partially implemented / static and OS-level separation
    pending. Network/control and storage callbacks use distinct execution
    domains; startup scans, reads, creation, resume and deletion run on
    storage, and the network thread performs only lexical path checks. The
    daemon is still monolithic, so the process invariant is not claimed.
- [ ] **[TORRENT-IPC-004]** Add Android/Windows/OpenBSD IPC mapping for torrent control without bypassing platform restrictions.
  - Priority P2; Status Partially implemented / static; Windows TUI uses the named-pipe transport; Android same-process service and OpenBSD runtime mapping remain pending.
- [ ] **[TORRENT-IPC-005]** Remove unbounded `.wait()` calls on the JSON-RPC I/O thread for torrent-get/set/DHT snapshots; use bounded waits/timeouts.
  - Priority P1; Status Implemented / static; all four RPC service waits bounded to CONTROL_DEFAULT_TIMEOUT with self-contained packaged tasks; dynamic timeout test pending.
- [ ] **[TORRENT-SEC-001]** Harden bencode/torrent parsing: bounds, depth, integer/length overflow, piece/file counts, duplicate/colliding paths and allocation limits.
  - Priority P0; Status Implemented / fuzz pending; files `Torrents.cpp`, tests.
- [ ] **[TORRENT-SEC-002]** Harden filesystem operations: traversal, absolute paths, `..`, symlinks/hardlinks, permissions, delete-local-data containment and TOCTOU.
  - Priority P0; Status Implemented / static; anchored no-follow
    open/create/read/write helpers, lexical network-side root checks,
    storage-side revalidation of every path, and bounded resume handling.
    Windows pre-open TOCTOU, hard links and rename races remain documented
    residual risks.
- [ ] **[TORRENT-SEC-003]** Audit malicious peers, message lengths, fragmentation, piece verification, partial writes, resume integrity and memory/open-file bounds.
  - Priority P0; Status Statically reviewed / sanitizer-fuzz pending; dynamic/fuzz validation pending.
- [ ] **[TORRENT-SEC-004]** Remove browser/clearnet exposure and document RPC threat model and incompatible changes.
  - Priority P0; Status Implemented / dynamic validation pending; `docs/torrent/security.md`.
- [ ] **[TORRENT-SEC-005]** Validate magnet info-hash length/alphabet (hex/base32), reject partial hashes, and bound startup `.torrent` loading.
  - Priority P0; Status Implemented / static review; tests for bounded file reads added; magnet runtime test pending.

## O. Perl migration of project scripts

- [x] **[PERL-001]** Recursively inventory maintained Python scripts and consumers (shebangs, Make/CMake/Gradle/workflows), excluding third-party/generated content.
  - Priority P0; Status Implemented / static; refreshed inventory includes the formerly exempt agent-knowledge validator and its contract suite. They are the only two remaining maintained Python sources at migration start; no other embedded executor or Python dependency manifest was found. Historical i2pdctl migration is retained; see PERL-010 for the complete validator port and pending equivalence evidence.
- [x] **[PERL-002]** Rewrite `i2pdctl` in portable Perl 5, preserving CLI, env defaults, JSON-RPC semantics, output and exit codes.
  - Priority P0; Status Implemented / static; core modules preferred; OpenBSD base Perl compatibility. Dynamic TLS validation pending.
- [x] **[PERL-003]** Update `tools/CMakeLists.txt`, docs, packagers and all invocations to the Perl script; remove Python only after consumer migration.
  - Priority P0; Status Implemented / static; CMake installs the Perl script and registers Perl tests. CI install validation pending.
- [x] **[PERL-004]** Add `perl -c`, Test::More argument/JSON/HTTP regression tests and local fake-server coverage.
  - Priority P0; Status Implemented / static; `i2pdctl.t`, `validate-branding.t` and CMake CTest hooks prepared. Dynamic execution pending CI.
- [x] **[PERL-005]** Document TLS fallback/dependencies; no CPAN runtime downloads; no Perl runtime dependency for the C++ daemon.
  - Priority P1; Status Implemented / static; docs and `.perlcriticrc` updated. Dynamic OpenBSD/Linux validation pending.
- [x] **[PERL-SEC-001]** Audit untrusted input, shell injection, path traversal, temp files/symlinks, permissions, Unicode, regex safety, dynamic loading and destructive operations.
  - Priority P0; Status Implemented / static; no `eval STRING` on external data; no shell interpolation; proxy environment variables are removed, relative `PATH` entries are ignored for `openssl`, and `perl-portability.t` rejects Python remnants, non-core modules and unsafe process/chmod/temp patterns.
- [x] **[PERL-SEC-002]** Preserve self-signed HTTPS behavior with a safe `openssl s_client` fallback when `IO::Socket::SSL` is unavailable; never silently downgrade to cleartext.
  - Priority P0; Status Implemented / static; argument-list `IPC::Open3`, bounded TLS exchange, proxy suppression and no-cleartext refusal; live TLS fixture pending.
- [x] **[PERL-SEC-003]** Validate `perl -c`, optional Perl::Critic, Test::More, invalid args, Unicode, filesystem errors and idempotence.
  - Priority P1; Status Implemented / static; CMake registers syntax, portability, Test::More, install-layout and opt-in `perl-critic` checks; proxy/idempotence regressions added; dynamic execution pending CI.
- [x] **[PERL-SEC-004]** Add transport regressions for URL injection, chunk framing, size limits, TLS fallback argv/no-cleartext and C0/C1 output escaping.
  - Priority P0; Status Implemented / static in `tools/tests/i2pdctl.t`; real TLS/OpenBSD execution pending.
- [x] **[PERL-006]** Add a Test::More wrapper and CTest target for the static branding validator.
  - Priority P2; Status Implemented / static; `tools/tests/validate-branding.t` and `perl-validate-branding` prepared. Pending CI.
- [x] **[PERL-007]** Make the Python-free/portability guard complete and self-checking.
  - Priority P1; Status Implemented / static; Pending CI tests. The guard detects `python3`/`pip`/`PYTHONPATH`, `.py.in`/Cython/notebook forms, BOM and line-2 shebangs, `require` imports, pipe/temp/chmod hazards, missing consumer files and inventory drift across CMake/Make/Gradle/CI/Debian/RPM/Docker/Windows consumers. The inventory now includes `android/tools/check-android-jni-symbols.pl`, `i18n/check-i18n-catalogs.pl` and `tools/tests/maintenance-checkers.t`; `i18n/*.pl` is discovered; `tools/scripts/check-doc-nav.pl` is executable; `.gitignore`/`.dockerignore`/`tests/check-i18n.cmake`/`tests/check-tools-inventory.cmake` are consumers; and the stale Eclipse-PyDev/Sphinx ignore entries were removed.
- [x] **[PERL-009]** Register the new Perl guards and add negative checker fixtures.
  - Priority P1; Status Implemented / static; Pending CI tests. `check-android-jni-symbols.pl` and `check-i18n-catalogs.pl` are in `I2PD_PERL_SYNTAX_SCRIPTS`, the `perl-critic` list and the workflow shell lane; `android-jni-symbols-static` runs the JNI parity check; `perl-maintenance-checkers` builds temporary trees and asserts the link, navigation and JNI checkers fail on a broken input and pass on the repaired one. `i18n-static` degrades to a status message when Perl is absent instead of making Perl mandatory. A dispatch-only `perl_quality` job installs the distribution `libperl-critic-perl` package, compiles every maintained script, runs the Test::More suites and the critic profile without CPAN.
  - Files: `tools/tests/perl-portability.t`, new `tools/tests/maintenance-checkers.t`, `tools/CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/check-i18n.cmake`, `.github/workflows/build.yml`.
- [ ] **[PERL-008]** Harden `i2pdctl` transport and output paths and verify install attribution.
  - Priority P0; Status implemented by static analysis; `_which` only accepts absolute `PATH` entries and resolves `openssl` absolutely; proxy variables are deleted in a localized `%ENV`; UTF-8 passwords are decoded at the environment boundary; server/CLI values are ASCII/control escaped; duplicate `raw_info` methods collapse. The install lane checks all 15 tools, `i2pdctl` and `LICENSE.i2pd-tools`; Perl::Critic remains optional and non-fatal when unavailable. Live TLS/OpenBSD/Windows tests pending.

## S. Torrent/Perl build and tests

- [ ] **[BUILD-011]** Add `TorrentsControl.cpp` to explicit CMake source lists; keep torrents optional and TUI optional.
  - Priority P0; Status Implemented / CI build pending; `build/CMakeLists.txt`.
- [ ] **[BUILD-012]** Ensure daemon/torrent engine builds without ncurses and without Perl runtime; no GNU Make.
  - Priority P0; Status Pending.
- [x] **[BUILD-013]** Install the Perl `i2pdctl` with correct interpreter/permissions and remove Python installation.
  - Priority P1; Status Implemented / static; `install(PROGRAMS)` preserves the portable shebang and executable mode, `perl-install-layout` installs only the `Tools` component into a private prefix and validates the result; CI execution pending.
- [ ] **[BUILD-014]** Make the POSIX make front-end actually build, install and clean safely.
  - Priority P1; Status implemented by static analysis; pending CI. Root and tests Makefiles declare `.PHONY`, default to `all`, build before install, forward `DESTDIR`/`PREFIX`, guard `BUILD_DIR` on clean, and keep `tools`/`tui` from being treated as existing source directories.
  - Files: `Makefile`, `tests/Makefile`, `tests/check-packaging.cmake`, `tests/check-build-system.cmake`.
  - Validation: Linux `make`/`bmake` and OpenBSD front-end runs pending.
- [ ] **[BUILD-015]** Modernize install components and exported package configuration.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Headers, `install(EXPORT)` and `i2pdConfig*.cmake` use the `Development` component; systemd units use an architecture-independent path; docs/man install independently of `WITH_BINARY`; `configure_package_config_file`/`@PACKAGE_INIT@` make the exported include paths relocatable and multiarch-safe. BUILD-018 corrects the earlier Boost.JSON/URL model: their compiled libraries are required, and the installed config re-finds enabled components.
  - Files: `build/CMakeLists.txt`, `build/cmake/i2pdConfig.cmake`, `build/CMakePresets.json`, `docs/build-system.md`, `docs/dependencies.md`.
  - Validation: per-component staging, consumer `find_package`, multiarch/OpenBSD install tests pending.
- [ ] **[BUILD-028]** Correct and revalidate failures from the 2026-10-31 CI batch.
  - Priority P0; Status In progress; corrections Implemented / static; Pending CI compilation; Pending CI tests. Runs 41207325363 (Linux/Android), 41207324984 (Windows), 41207325119 (OpenBSD), 41207325136 (Fuzzing) and 41207325472 (Packaging) ran on published SHA 46738ddf6f0f9b8e01e31d7c28bc6396215f82e8, equal to local HEAD at audit start. CE-038 corrects malformed nested comments in two shared HTTP test sources that stopped Linux GCC/Clang, OpenSSL 3/4, sanitizers, Windows MSYS2 and OpenBSD. CE-039 fixes Doxygen comment nesting; CE-040 replaces removed AGP android.bootClasspath with the pinned SDKComponents provider; CE-041 narrows Perl's Python ban to the required canonical validator and black-box contract test; CE-042/043 correct stale Windows role and IPC endpoint assertions. CE-044 remains In progress because the Debian remove/purge job exited 1 without identifying which assertion failed; the exact generated postrm was inspected and the workflow now labels each lifecycle assertion for the next manual run. Linux CMake installed-consumer, Android native build/unit tests/Lint/APK assembly, OpenSSL capability probes, Debian package/Lintian/DEP-8 and selected MSVC compilation succeeded on that SHA. Fuzzing also passed, but none validates local corrections.
  - Files: tests/test-http-req.cpp, tests/test-http-res.cpp, privsep/OpenBSDSandbox.h, android/app/build.gradle, tools/tests/perl-portability.t, tests/test-privsep-windows-supervisor.cpp, tests/test-privsep-windows-ipc.cpp, .github/workflows/packaging.yml, tests/check-packaging.cmake, docs/ci/COMPILATION-ERRORS.md, AGENTS.md and affected Skills.
  - Validation: delegated static review and exact-run artifact inspection only; no local build, compiler, CTest, Gradle, Doxygen, Perl suite or package install. Debian lifecycle root remains under investigation; all corrected code/config requires manual CI on a new revision.
- [ ] **[BUILD-029]** Resolve the 2026-10-31 compile and warning batch and establish warning-clean platform lanes.
  - Priority P0; Status In progress; source/test fixes are Implemented / static; Pending CI compilation and Pending CI tests. The prior runs 41222224440/27216/29438/31944/33937 used SHA `45f5f739aa47ed87aa7462e9b040c0db601bc667`; latest Linux/Android, Windows, OpenBSD, Fuzzing and Packaging runs 41226171242/168239/173721/176399/179732 used `abe09136c84d1a4df487306dad6a7eb8e2034806`. The shared test compile root is now identified as unqualified `i2p` tunnel-build constants (CE-046); Android's pre-Gradle Chinese plural guard is corrected locally (CE-047). The new logs also expose eight first-party unused parameter warnings, two unused test symbols, CMake CMP0167's developer warning and a Debian remove check that tested empty-directory survival rather than persistent data. Static fixes and exact-SHA evidence are in CE-044/046/047 and CW-001..CW-009.
  - Remaining: rerun the affected matrix on a revision containing these edits; resolve the external Boost.Asio OpenBSD `strcat` warning through a maintained fix if technically available; review 17 retained Android Lint findings (ChromeOsAbiSupport 2, VectorPath 12, NestedWeights 1, Overdraw 2) without weakening ABI or changing brand geometry; investigate any additional warnings exposed after the shared compile root is cleared. No global `-Werror`/`/WX` until owned warnings are clear across supported lanes.
  - Files: `tests/test-base-64.cpp`, `privsep/Protocol.h`, `privsep/WindowsSupervisor.h`, `tools/vanity.hpp`, `tools/tests/cpp-comment-integrity.t`, `Win32/GracefulShutdown.h`, `Win32/Win32App.cpp`, `tests/test-win32-shutdown-deadline.cpp`, `tests/test-daemon-init-rollback.cpp`, `libi2pd/LeaseSet.cpp`, Android app sources/resources, `build/CMakeLists.txt`, `.github/workflows/build.yml`, CI inventories and relevant skills.
  - Validation: static source/diff review only; Android XML/resources were checked by the Android subagent. No compiler, CMake configure/build, CTest, Perl test, Gradle, Lint, package, sanitizer or workflow was run against these local changes. All dynamic validation remains pending; prior runs do not validate this tree.
- [ ] **[BUILD-016]** Remove obsolete build/dependency workarounds and pin packaging generators.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. CMake minimum is 3.24, OpenBSD rejects Unix Makefiles, Unix TUI dependency failure is explicit unless `I2PD_TUI_REQUIRED=OFF`, static discovery handles `.lib`, unused CMake modules were removed, RPM requires Ninja/Boost.JSON/URL, uses `%{_vpath_builddir}` instead of old Fedora/Mageia branches and no longer requires ENGINE, i2pd-git certificate links are fixed, static package tmpfiles path is corrected, and the Docker runtime installs zlib plus compiled Boost.JSON/URL libraries (BUILD-018 correction).
  - Files: `build/CMakeLists.txt`, `build/build_mingw.cmd`, `contrib/rpm/*.spec`, `contrib/static/package.sh`, `contrib/docker/Dockerfile`, `.dockerignore`, `debian/control`.
  - Validation: Fedora 43/44, static bundle, Docker, MSVC/MinGW and packaging checks pending.
- [ ] **[BUILD-017]** Add manual CI for install components, POSIX make and package consumption.
  - Priority P1; Status implemented in workflow definitions; pending dispatch. A manual Linux job stages each component and compiles an external consumer against the exported package; the OpenBSD job installs ncurses and asserts the TUI; the fuzz job instruments the linked libraries.
  - Files: `.github/workflows/build.yml`, `build-openbsd.yml`, `fuzz.yml`, `tests/check-packaging.cmake`.
  - Validation: no workflow was dispatched.
- [ ] **[BUILD-018]** Audit and correct static compilation/linkage integration after the publication series.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests.
  - Corrections: compiled Boost.JSON/URL linkage and exported discovery/Docker runtime; native translation helper namespace; torrent fixture declaration order; Linux Landlock UAPI portability; MinGW PE hardening. Direct POSIX/memory includes and explicit Windows import/macro contracts remove transitive assumptions. SB-004 is Dropped (pinned API supports overload): Material 1.14.0 accepts resource IDs; no Android source fix was needed.
  - Files/evidence: `docs/static-build-audit.md` (scope, SB-001..006, integration improvements and residuals), `build/CMakeLists.txt`, native/Android sources and paired regressions.
  - Validation: all six subsystem reviews are static; Linux/OpenBSD/Windows/Android, OpenSSL/LibreSSL, no-torrents, 32-/64-bit, old/new UAPI and installed-consumer compilation remain pending manual CI. No local build or test, workflow dispatch, commit or push.
- [ ] **[BUILD-019]** Modernize CMake targets, install/export, dependency detection and manual packaging CI.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. One `i2pd_apply_dialect()` helper now owns capability, `BOOST_ASIO_HAS_SNPRINTF` and Windows SDK definitions for `libi2pd`, `i2pd_privsep` and `i2pd-tui`; `libi2pd` exposes one merged Windows import list; the daemon source list is shared with the Android JNI target, which no longer compiles the AF_UNIX TUI server. `CheckAtomic` reports `I2PD_ATOMIC_LIBRARIES` and restores probe state; static builds reject sanitizer/JNI combinations and restore finder suffixes; Boost.Container is optional for static Boost.JSON. `i2pd_privsep` installs its exported headers; `i2pdConfig.cmake` validates the zlib/Boost/OpenSSL components and supports Libraries-only staging. Torrent engine tests are compiled only with `WITH_TORRENTS=ON`; `tests/Makefile` is a forwarding shim; Perl checks can be made mandatory. Presets use schema 5 with install/CI presets. Packaging: OpenBSD DESCR/TUI assets/WANTLIB, Docker builder Boost packages, RPM Fedora guard/man path, and manual static-musl/container jobs.
  - Files: `build/CMakeLists.txt`, `build/cmake_modules/CheckAtomic.cmake`, `build/cmake/i2pdConfig.cmake`, `build/CMakePresets.json`, `tests/CMakeLists.txt`, `tests/Makefile`, `tests/check-*.cmake`, Android Gradle/CMake/check-config, workflows, packaging files, docs and build skill.
  - Residual: package-manager execution (RPM/static/OpenBSD port), Android Gradle/APK/device, MSVC/MinGW link and OpenSSL/LibreSSL floor lanes remain pending manual CI.
- [ ] **[BUILD-020]** Audit and correct compile/link seams before the next manual CI dispatch.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Six read-only passes (core C++23, transports/crypto/protocols, IPC/privsep, torrent/TUI/tools, Android/JNI, CMake/linkage) found and corrected: the stale `TunnelTest` `.first`/`.second` accesses; the unqualified `i2p::client::STOP_ON_SERVICE_TIMEOUT`; duplicated `WindowsChannel::m_Role`/`m_RoleSet`; the missing `IsCurrentProcessInJobObject()` definition; `_ANDROID__` versus `__ANDROID__` rollback guards; C++23 `std::string + std::string_view` translations in the TUI; missing `<openssl/hmac.h>`, `<cctype>`, `<cstring>`, `<unordered_map>` and other direct includes; the wide Windows worker-nonce test types; the AF_UNIX test guard; the OpenSSL linked-probe `<openssl/bn.h>`; preset schema 3.25; atomic/`i2pd_privsep` link propagation; and the duplicate tools-licence install. The 2026-10-26 workflows on `a2b8dc4` found additional C++ compile errors in `Destination.cpp`, the garlic session snapshot, `SSU2Session.cpp`, `Streaming.h`, `TunnelPool.cpp`, `SOCKS.h` and `I2PControl.cpp`; these are now corrected locally. The same run found the `dh-apparmor` Debian dependency omission and an i18n checker false positive for adjacent C++ literals. Packaging source licenses now live at the repository root, outside `docs/`; installed paths remain unchanged. `check-i18n.cmake` pins translation concatenation.
  - Latest workflow pass (2026-10-26, published `b9cbdaa8`): `BOB.cpp` used a const socket for Asio's non-const peer operations; the Win32 token helpers shadowed `TOKEN_INFORMATION_CLASS` enumerators; `ParseList`/`ParseDictionary` are `size_t`; `Mapping` lacked assignment after its move constructor; the i18n checker lost `$2` to a nested match; the container contract used an invalid CMake escape; Alpine dropped `miniupnpc-static`; and the Perl `i2pdctl` test expected obsolete argparse quoting. The six-subsystem follow-up also corrected the OpenBSD `imsg_get`/`imsgbuf_get` split with a `libutil` probe, `_GNU_SOURCE` for IPC credentials, direct standard/OpenSSL includes, the `OPENSSL_PQ 0` fallback, the unused `AsyncUpstreamSockRead()` declaration, the NTCP2 SipHash provider parameter, the SSU2 PeerTest null guard, the tools-test CMake escapes and licence component, the workspace artifact path, and the Android status/internal-storage/reseed/dimension contracts. All are corrected by static analysis.
  - Files: `libi2pd/{TunnelPool,Streaming,Crypto,Log,SSU2Session,Queue,Gost,Socks5,Transports,TransportSession,NetDbRequests,Blinding,util,Config,IdentMetrics,NTCP2}.{h,cpp}`, `privsep/{WindowsIpc.cpp,WindowsIpc.h,WindowsSupervisor.cpp,Channel,OpenBSDImsg,Supervisor}.cpp`, `daemon/{Daemon.cpp,I2PControlHandlers.h}`, `tui/main.cpp`, `libi2pd_client/{BOB.cpp,TorrentsDHT.cpp,HTTPProxy.cpp,ClientContext.cpp,MatchedDestination.h,TorrentPayloadStorage.h,SOCKS.cpp,SOCKS.h}`, `tests/{test-privsep-windows-ipc,test-i2pcontrol-socket}.cpp`, `tests/CMakeLists.txt`, `build/{CMakeLists.txt,CMakePresets.json}`, `tools/{CMakeLists.txt,test-perl-install.cmake,test-tools-cli.cmake,test-tools-inventory.cmake,tests/i2pdctl.t}`, `tests/check-{build-system,i18n,packaging,legal-metadata}.cmake`, `i18n/check-i18n-catalogs.pl`, `contrib/static/build-musl.sh`, `.github/workflows/packaging.yml`, Android status/DaemonWrapper/reseed/resources, `docs/static-build-audit.md` and owning skills.
  - Validation: compile-free checks only (`check-build-system`, `check-i18n`, `check-agent-skills`, `check-language-modernization`, `check-services`, `check-legal-metadata`, docs/branding, `git diff --check`). Latest published results are from `a2b8dc4` and the cancelled `b9cbdaa8` batch; they do not validate the corrections in this tree. No compiler, configure, CTest, Gradle, device, package or new workflow run was performed; the fixes are not compiled.
  - Residual: probe-dependent installed-header macros, full Windows/OpenBSD/LibreSSL/32-bit lanes, Android D8/ART and the remaining `TEST-036` negative coverage stay open.
- [x] **[BUILD-021]** Correct the first-pass failures of the manually dispatched `88ac1e92` workflows.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Runs 40411690766 (Linux/Android), 40411699490 (OpenBSD), 40411695544 (Windows), 40411703834 (Fuzzing) and 40411709057 (Packaging) were read with `gh`. Confirmed roots: unqualified `i2p::client::I2PTunnelHTTPHeader` in `HTTPProxy.cpp`; the non-existent `ip::address::to_string(error_code&)` in `ClientContext.cpp`; MSVC `pid_t` in the public `privsep/Worker.h`; `basic_waitable_timer::cancel(error_code&)` in `I2CP.cpp`/`SAM.cpp`; the gitignored Doxygen output directory; static OpenSSL archive order (`libssl` before `libcrypto`); and ShellCheck SC2317/SC2329 on the unused SysV LSB shim. All are corrected locally; CE-001..CE-008 in `docs/ci/COMPILATION-ERRORS.md` carry the original diagnostics.
  - Files: `libi2pd_client/{HTTPProxy.cpp,ClientContext.cpp,I2CP.cpp,SAM.cpp}`, `privsep/Worker.h`, `build/CMakeLists.txt`, `.github/workflows/build.yml`, `contrib/sysvinit/i2pd`, `tests/check-{build-system,services}.cmake`, `docs/ci/COMPILATION-ERRORS.md`, `docs/source-documentation.md`.
  - Validation: CI logs are evidence for `88ac1e92` only; the corrections are not compiled. Compile-free checks (`check-build-system`, `check-services`, `check-control-security`, `check-i18n`, `check-agent-skills`, docs links/nav) and `shellcheck -s sh contrib/sysvinit/i2pd` pass locally. No compiler, configure, CTest, Gradle, Doxygen, package or new workflow dispatch was performed.
  - Residual: after these blockers, the remaining Windows/MSVC, Android D8/R8, Doxygen warning, static `-static` link closure and full CTest expectations are still unverified.
- [x] **[BUILD-022]** Remove the warning classes reported by the `88ac1e92` CI logs.
  - Priority P1; Status Implemented / static; Pending CI compilation. Fixed the cross-platform `/*`-inside-comment warnings (`I2PTunnelAccessFilter`), the unused SSU2 lambda capture, the hidden `HTTPProxyClientConnection::Start`, the OpenBSD-only unused namespace helper, the OpenSSL 4 `X509_NAME_get_text_by_NID` deprecation (new bounded `i2p::crypto::GetX509NameTextByNID`), and the Windows CRT `getenv`/`strerror`/`_wopen` warnings (`_dupenv_s`, `std::generic_category`, `_wsopen_s`). MSVC narrowing/shadow/unused-parameter classes were corrected with explicit bounds/casts, unnamed parameters, renamed locals and `size_t` counters; `TorrentsDHT` bit indices no longer wrap through `uint8_t`.
  - Files: `libi2pd/{Crypto.h,Family.cpp,Reseed.cpp,TransportConnector.h,ECIESX25519AEADRatchetSession.cpp,SSU2Session.cpp}`, `libi2pd_client/{HTTPProxy.cpp,I2PTunnelAccessFilter.cpp/.h,I2CP.cpp,SAM.cpp,Torrents.cpp,Torrents.h,TorrentsDHT.cpp,TorrentsDHT.h,TorrentsControl.cpp,TorrentsComments.cpp,TorrentsRPC.cpp,TorrentsCreator.cpp}`, `i18n/I18N.cpp`, `privsep/{Worker.cpp,WindowsSupervisor.h}`.
  - Validation: compile-free checks and source inspection only; MSVC/MinGW and OpenSSL 4 warning output remains Pending CI.
- [x] **[CONC-029]** Synchronize transport and console lifetime contracts.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `Transports::IsTrustedRouter()` now takes `m_TrustedRoutersMutex` before the emptiness test (RT-015); the POSIX TUI client connects with a bounded 2 s attempt and retry interval; outbound deferred handlers use a weak lifetime token plus the run generation; the Android blocked-address dialog captures its view generation and `TorrentSafCreator` tolerates a null progress consumer. `tests/test-transports-prestart-send.cpp` drives a two-thread trusted-set loop for TSan. TF-058's registry snapshot fixture now barriers after each reader's first observation instead of assuming thread creation schedules readers.
- [ ] **[SEC-034]** Close remaining sensitive filesystem and crypto cleanup paths.
  - Priority P1; Status Partially implemented / static; Pending CI compilation; Pending CI tests. Removed `FS::CreatePrivateFile` and changed private key/router persistent creation to the validated atomic writer. LeaseSet DH/PSK `authInput`, `okm` and producer salt now use scoped cleansing. The direct logger now opens validated append handles without following path symlinks/reparse points, rejects non-regular or multi-link files, and applies POSIX 0600 / protected Windows owner+SYSTEM DACL. Logger regressions cover link refusal, privacy and rotation; Linux storage checks symlink replacement/mode, and NetDb persistence pins empty identity to an empty path. Capacity-wide secret-container cleansing was tracked separately as CRY-237 and is now Implemented / static with residual compatibility-holder caveats in the December 25 section. All changes await CI.
- [ ] **[TUI-014]** Fix remaining TUI protocol/width boundary defects.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. `TerminalWin32::Put` uses the shared column-budget/UTF-8 decoder; `COLORFGBG` now requires the complete `fg;bg[:fg;bg...]` grammar before enabling default colours; POSIX `Put` renders NUL visibly so `addnstr` cannot discard following bytes; and both client readers accept LF after 128 header bytes while rejecting byte 129 without consuming payload. Regressions cover valid/malformed colour hints, exact/overflow header bounds, payload alignment and the NUL source contract. All changes await manual CI.
- [ ] **[ANDROID-036]** Harden address-book/SAF UI callback state.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. Fixed by RT-021: the blocked-address dialog captures its generation, export/create picker results are generation- and `isAdded()`-fenced, and `TorrentSafCreator` tolerates a null progress consumer. Static review confirmed subscription removal routes its confirmed action through the shared `submitSubscription` busy/generation gate; `RouterService.mergeLogs()` caps retained entries at `MAX_LOG_ENTRIES` before publication. `check-control-security.cmake` now pins these seams. Android UI/runtime and Java 25 CI remain pending.
- [ ] **[TOOL-019]** Correct remaining tool CLI/crypto initialization contracts.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. Crypto initialization fails closed across tool consumers; `vain` sends help to stdout/0 and rejected arguments to stderr/1, and collision names retain the matched address with advancing suffixes. Registration consumers now share typed, operand-free diagnostics including DEL, backslash, empty and overlong names before key reads; boundary and all-consumer CLI regressions are prepared. Actual collision and CLI execution remain pending CI.
- [ ] **[PKG-029]** Reconcile Debian tmpfiles mode with the upgrade guarantee.
  - Priority P2; Status Pending. `debian/i2pd.tmpfiles` re-applies `0700 i2pd:i2pd` on every boot, so an administrator-widened log/state directory is reverted despite the postinst promise that modes survive upgrades. The limitation is documented in `docs/packaging/DEBIAN.md` and `docs/packaging/COMPATIBILITY.md`; decide whether directory mode is immutable policy or mutable operator state and add an install/upgrade/tmpfiles regression before closing. No local package or tmpfiles run.
- [x] **[PKG-030]** Multi-distribution packaging documentation, Arch/Artix recipes and metadata contract.
  - Priority P1; Status Implemented / static; Validated by CI (scoped) on `79cf34a95`: Arch/Artix `51612639313`, Fedora `51612645099`, Debian derivatives `51612707008`, Packaging `51612650351`, Homebrew `51614061005`, reproducibility `51612724948`, metadata `51612719187`, Agent `51612656071`. Added `docs/packaging/README.md`, `DEBIAN.md`, `DEVUAN.md`, `UBUNTU.md`, `APPARMOR.md`, `ARCH.md`, `ARTIX.md`, `PACMAN.md`, `REPRODUCIBILITY.md` and `COMPATIBILITY.md`, updated the Fedora/Atomic/SELinux/Homebrew pages, MkDocs navigation, README/index/install/CHANGELOG, and linked `INIT-SYSTEMS.md` (owned by the init/service workstream). Added Arch `openi2pd`/`openi2pd-git` and Artix `openi2pd` plus OpenRC/runit/s6/dinit recipes with conflicts/provides against upstream `i2pd`, and extended `tools/scripts/update-packaging-metadata.pl` for `PKGBUILD`/paired `.SRCINFO` metadata. Preserved `i2pd` identifiers/paths and no `/etc/openi2pd` migration; stated published 4.1.0 artifacts remain historical evidence and no new release exists. `makepkg`/namcap/pacman, Devuan container/autopkgtest, Ubuntu universe/`.ddeb` and AppArmor parsing passed in the runs above; clean-chroot, booted service start, VM/Atomic/piuparts and AppArmor/SELinux enforcing remain open (`PKG-032`). Files: `docs/packaging/**`, `docs/{mkdocs.yml,index.md,BUILD-REGRESSIONS.md,ci.md,user-guide/install.md}`, `README.md`, `CHANGELOG.md`, `AGENTS.md`, `.agents/skills/**`, `contrib/{arch,artix}/**`, `tools/scripts/update-packaging-metadata.pl`, `tests/check-{packaging,doc-*}` as applicable.
- [ ] **[PKG-031]** Correct historical Fedora/Homebrew/SELinux/static-lane findings and await fresh manual CI.
  - Priority P0; Status Partially implemented / static; Validated by CI (scoped) on `79cf34a95`: Fedora 44/45/Rawhide RPM build with 211 selected tests (203 passed + 8 capability skips; no clean-group rerun)/rpmlint/Mock and SELinux policy compile passed (`51612645099`), Homebrew x86_64/arm64 source validation passed (`51614061005`). Remaining opt-in Fedora Cloud VM, bootc/rpm-ostree multi-deployment, AppArmor/SELinux enforcing and clean-chroot/piuparts lanes remain pending. Historical runs: `51415543068` (Fedora RPM missing `pkgconfig(systemd)`, SELinux `portcon` module compile error, VM/Atomic lanes lacking `/dev/kvm`), `51415543679` (Homebrew seven formula style offenses), `51415564251` (service-contracts SELinux checker CMake regex error and Agent Skills perl-portcritic inventory failure), with `51415543404` metadata check success only. Static corrections cover the Fedora spec/scriptlet/tmpfiles naming alignment, policy `portcon`/core-state-write requirements, Homebrew style, checker regex and inventory; Fedora 44/45/Rawhide container/Mock/Cloud VM, bootc/rpm-ostree multi-deployment, AppArmor/SELinux enforcing and Homebrew Linux x86_64/arm64 runs remain pending on the corrected published revision. No local package/tool execution.
- [ ] **[PKG-032]** Distribution and init/security validation lanes for new packaging.
  - Priority P1; Status Partially implemented / static; Pending CI tests. Manual runs on `79cf34a95` passed Arch/Artix all rows (`51612639313`), Debian/Devuan/Ubuntu containers and Debian stable upgrade (`51612707008`), Fedora RPM/Mock/SELinux compile (`51612645099`), Packaging/service install matrix/static musl/container (`51612650351`), Homebrew both arches (`51614061005`) and Debian two-build reproducibility (`51612724948`). Remaining: booted SysV/systemd/OpenRC/runit/s6/dinit service starts, Fedora Cloud/Atomic/bootc VM install/rollback, AppArmor/SELinux enforcing and AVC/audit checks, opt-in clean-chroot, Ubuntu upgrade lifecycle and host piuparts, non-root SysV tmpfs `/run/i2pd`, OpenBSD `pkg_create`/`pkg_add`/rcctl, and published packages/bottles. Devuan Excalibur container evidence passed; Daedalus and Debian 12 remain blocked by default GCC 12/Boost 1.74. Static packages may omit AppArmor/SELinux policy (pending decision).
- [ ] **[PKG-033]** Container/OpenBSD/static-package hardening follow-ups.
  - Priority P2; Status Implemented / static; Partially validated by CI on `79cf34a95`: `packaging.yml` run `51612650351` passed static-musl build/package and container image build, and OpenBSD native build/tests passed (`51612678445`). Remaining: container/static-package runtime execution, `pkg_create`/`pkg_add`/rc.d, Alpine/container digest pinning and non-Debian two-build reproducibility; static bundled notices/SPDX provenance and static-policy decision remain open.
- [ ] **[BUILD-037]** Resolve current published CI failures and sanitizer findings.
  - Priority P0; Status In progress; local corrections Implemented / static; Pending CI compilation; Pending CI tests. Published SHA `56f17c0f47a3d1a328be6c54df7b661c480924f8` runs: Linux/OpenSSL 3 `41364855256`, OpenSSL 4 `41364858202`, Android `41364864089`, Validation `41364867079`, Windows `41364870388`, OpenBSD `41364873438`, Linux packaging/install `41364861389` (success), Packaging `41364876230` (success). Current Android Javac errors are CE-072. CTest failures, sanitizer diagnostics, leaks, lifecycle timeouts and Windows heap-corruption statuses are recorded in `TEST-FAILURES.md` and `RUNTIME-ERRORS.md`; do not infer unresolved causes. Static corrections currently include named backing strings for two borrowed-view fixtures, raw-integer enum validation before conversion, removal of the unsafe private-file helper, atomic sensitive-file fallback writes, empty-identity path rejection, absolute-root validation in the DataStorage encoder, unauthorized-descriptor rejection coverage, persistent restart backoff across replacement handshakes, corrected DHT self-plus-peer persistence expectations, scoped LeaseSet secret cleansing, I2PControl inode-reuse fixture correction, Android snapshot error redaction and guarded CMP0144/CMP0167 policy selection for project and installed-package Boost discovery. Fixes are uncommitted and have no CI evidence.
  - Remaining: identify EdDSA stack-buffer underflow from a symbolized run; map three LeakSanitizer allocation stacks; resolve listed Linux/OpenBSD/Windows tests and Perl::Critic findings after the filename-format correction; investigate current CMake/AGP warnings; continue the separate I2CPServer and streaming ping lifecycle audits. Search related APIs and platform branches for each confirmed root. The Doxygen `std::bind` link is now marked as code; documentation CI remains pending. TF-048 was a malformed base64 fixture (concatenated padded groups), TF-049 reused a stopped Asio context between writes, and TF-058 raced reader scheduling against registry deletion; their fixtures now encode/synchronize the intended contracts. TF-057 lacked a `BN_CTX_start()` frame and now balances the temporary context frame. TF-060's socket recovery regression now uses a 17-byte frame because its purpose is detecting a truncated header-sized receive buffer; maximum payload codec cases remain in place. These corrections remain pending CI. TF-056 now weak-captures cancelable destination timers, posted operations, request completions and I2CP callbacks in `Destination.cpp`/`I2CP.cpp`; the stopped-context regression covers a queued LeaseSet-creation callback. The destination session snapshot future also weak-captures its owner. BOB lookup/ping and inbound-receiver callbacks, SAM b33 datagram continuations and Streaming incoming/outgoing LeaseSet callbacks now weak-capture owners; `check-control-security.cmake` pins the callbacks statically. These changes are Implemented / static, Pending CI; no focused live SAM/BOB/Streaming lifetime regression is currently available. TF-059's backlog-dependent loop is replaced with deterministic clock/connect/sleep policy tests for timeout, EINTR and refusal, while the real path still covers success/reconnect. Implemented / static, Pending CI. SEC-034's direct log sink is now handle-backed and restrictive on POSIX/Windows, with link/mode/DACL/rotation regressions; it remains pending CI.
  - Latest read-only `gh` audit paginated 247 accessible runs (160 failures, 60 cancellations, 27 successes). Successful package/consumer logs still contain Lintian, deprecated apt, action-runtime and Landlock capability messages; they are not compiler warnings, and runner ABI 8 did not prove full network denial. `CW-013` corrects shared test support's MSVC C4996 `getenv` warning using `_dupenv_s` with owned storage; `CW-014` now implements `/GS`, `/sdl`, Control Flow Guard, ASLR and DEP for MSVC, with high-entropy ASLR on 64-bit. Both are Implemented / static and Pending CI compilation; binary mitigation behavior is not yet verified. The Linux `test-datastorage-client` backoff assertion still fails at 250 ms despite the existing shared retry policy; root cause is unresolved and requires exact artifact/log follow-up. EdDSA's cross-compiler positive-vector failures and ASan underflow remain separate unresolved findings; do not change crypto without symbolized evidence.
  - Validation: static review only. No local configure/build/compiler/test/sanitizer/Gradle or workflow dispatch was run. The published runs do not include local changes; a fresh manual run requires a published revision, and commits/pushes are prohibited here.
- [x] **[BUILD-023]** Correct the second layer of `b8c6473e` CI failures.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Runs 40416816523/40416823112/40416827033/40416830825 (Windows 40416819852 still running) exposed: const-correct X509 entry/data pointers in the new `Crypto.h` helper; unqualified `i2p::tools::LoadPrivateKeys` in `b33offlinekeys`; `string_view` copy-initialization in Android JNI; Doxygen placeholder tags; SOCKS missing `override`/unused fields; DHT signed/unsigned comparison; an unused local-control overload; and Boost.Asio endpoint formatting reaching `strcat` on OpenBSD. All are corrected locally; CE-009..CE-013 carry the evidence.
  - Files: `libi2pd/{Crypto.h,Log.h,Modern.h,Expected.h,TuiProtocol.h,FS.h,...}`, `libi2pd_client/{SOCKS.cpp,TorrentsDHT.cpp,...}`, `daemon/I2PControl.cpp`, `tools/b33offlinekeys.cpp`, `android/app/src/main/cpp/i2pd_android.cpp`, `docs/ci/COMPILATION-ERRORS.md`, plus comment escaping across protocol/client headers.
  - Validation: compile-free checks, docs links/nav, `shellcheck` and `git diff --check` pass; no compiler, CMake, CTest, Gradle, Doxygen or package run. Windows MSVC and the next Doxygen/OpenBSD lanes remain unverified.
- [x] **[BUILD-030]** Correct the `00929cd1` test, Windows IPC/supervisor and Debian remove failures.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Runs 41229374061 (Linux/Android), 41229377388 (OpenBSD), 41229371203 (Windows), 41229380998 (Fuzzing, success) and 41229383879 (Packaging) were read. Fixed: the shared `test-i2np-dispatch-policy` missing `i2p::client` include/import; Windows IPC max-payload test direction (the core-side `Error` was already allowed); Windows supervisor write-root validation before AppContainer creation (handle-neutral fail-closed path); Debian remove fixture moved to real `netDb` state; SOCKS direct Asio address formatting replaced by `FormatAddress` to remove the OpenBSD `strcat` linker warning; Android R8 discovery made independent of a single Gradle cache layout. CE-048..CE-054 and RT-001..RT-003 record the evidence, including the remaining MSVC tuple/narrowing/macro warnings.
  - Files: `tests/{test-i2np-dispatch-policy,test-privsep-windows-ipc}.cpp`, `privsep/WindowsSupervisor.cpp`, `libi2pd_client/{SOCKS.cpp,Torrents.cpp,TorrentsTunnel.cpp}`, `tui/main.cpp`, `.github/workflows/{build,packaging}.yml`, `contrib/static/debian/i2pd.lintian-overrides`, `tests/test-tui-win32-pipe.cpp`, `tests/check-packaging.cmake`, `docs/ci/{COMPILATION-ERRORS,COMPILATION-WARNINGS,COMPILATION-PATTERNS,RUNTIME-ERRORS,TEST-FAILURES,REGRESSION-PATTERNS}.md`, `docs/mkdocs.yml`, owning skills.
  - Validation: compile-free checks, agent-knowledge validator, docs links/nav and `git diff --check` pass. No compiler, CTest, Gradle, Doxygen, package or workflow run; Windows MSVC/OpenBSD/Doxygen/Debian results remain pending.
- [x] **[BUILD-034]** Correct the `4e776a39` span, Windows containment and fixture failures.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Runs 41320539612 (Linux/Android), 41320545934 (OpenBSD), 41320542948 (Windows), 41320548839 (Fuzzing, success) and 41320551977 (Packaging, success) were read. Fixed the `std::string`-to-`std::span<const uint8_t>` compile blocker in `test-datastorage-protocol` (CE-069); the Win32 reserved-device fixture trap that made `i2pbase64`/`b33address` NUL cases read the NUL device (TF-044), including the vacuous `b33address` case; the fragmented-router incomplete-message expectation (TF-045); the Windows live-worker test now spawns through `RunWindowsWorker`, and the spawn path builds a fresh command line per attempt, refuses missing/invalid Job containment and clears the listener/pipe name with the generation (RT-011); Windows `--version` now answers from the raw command line at the first `WinMain` instruction with no console attach and no CRT argv fallback, plus loader/import/probe diagnostics in the workflow and a Windows-only unobservable-banner rule (RT-010/TF-034); TUI bounded-container seams and the unguarded `expected` dereference are pinned (TF-046). The MSVC access violations remain open pending PageHeap/minidump (RT-012/TEST-039).
  - Files: `tests/{test-datastorage-protocol,test-tui-protocol,test-tunnel-endpoint-fragments,test-privsep-windows-{ipc,supervisor}}.cpp`, `tools/test-tools{,-cli,-regressions}.cmake`, `tools/tests/maintenance-checkers.t`, `privsep/{WindowsIpc.*,WindowsSupervisor.*}`, `daemon/i2pd.cpp`, `libi2pd/{Config.cpp,Config.h}`, `tests/check-binary-version.cmake`, `.github/workflows/build-windows.yml`, `docs/ci/*`, `docs/tools/i2pbase64.md`, `AGENTS.md`, owning skills.
  - Validation: all compile-free checkers, actionlint/yamllint, workflow policy, 54 Doxygen fixtures, Perl suites, docs links/nav and `git diff --check` pass. No compiler, CTest, sanitizer, Gradle or workflow run; every correction is Pending CI compilation/tests.
- [ ] **[TEST-039]** Reproduce the intermittent MSVC privsep/TUI access violations with PageHeap or a minidump.
  - Priority P1; Status Intermittent (`CI failure` on 41320542948, full MSVC pass on the 41325980409 rerun of the same SHA); correction pending. `test-privsep-windows-ipc`, `test-privsep-windows-supervisor` (SEGFAULT) and `test-tui-protocol` (`0xc0000374`) crashed while the audited ownership chains and the unchanged TUI sources show no defect. Add an opt-in runner step that enables PageHeap for the selected tests and uploads the dump/log, then fix the first corrupting allocation. Do not guess a product change from the exit code alone.

- [x] **[PRIVSEP-032]** Correct channel buffer, refusal and sink-capability defects.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. RT-013: `ReceiveWithFd` keeps one fixed-capacity record buffer so a tolerated refusal cannot truncate the next record; attributability also requires `IsKnownMessageType`, so a typed `Error` never names an undecodable type (POSIX and Windows); `LogSink` derives `ConfigureLogFd`/`ConfigureLog` from the attached descriptor, so syslog/foreground sinks configure; the supervisor stale-reply drain is bounded by `MAX_DRAINED_STALE_REPLIES`; an empty `WriteBytes` writes nothing. `test-privsep-protocol` pins refusal recovery, the unknown-type fatal rule and descriptor authority; `test-privsep-log` configures a real descriptor-free worker; `test-privsep-worker-identity` pins the drain budget.
  - Files: `privsep/{Channel.*,LogWorker.*,Protocol.h,Supervisor.*,WindowsIpc.cpp}`, `tests/test-privsep-{protocol,log,worker-identity}.cpp`, `tests/test-datastorage-protocol.cpp`.
  - Validation: compile-free checkers only; no compiler, CTest or sanitizer run.
- [x] **[CONC-030]** Correct daemon control and admin-queue lifecycle defects.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. RT-014: `I2PControlService::Stop` keeps the thread object when called from a control handler and the owner joins it; a configured control failure now fails the POSIX start (Windows keeps `ThrowFatal`; Android's lifecycle helper owns the single rollback stop); an unusable certificate fails construction; `SIGINT` uses `BeginGracefulShutdown()`; the admin-queue stop releases a waiter with `Unavailable`; a TUI worker-creation failure no longer aborts the router start. `test-tui-ipc-regression` pins the stop release and restart.
  - Files: `daemon/{I2PControl.*,Daemon.cpp,UnixDaemon.cpp,TuiServer.cpp,TuiServerCommon.cpp}`, `tests/test-tui-ipc-regression.cpp`.
- [x] **[NET-173]** Correct transports deferred-timer and SSU2 proxy lifetime defects.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. RT-015: peer-test stagger timers capture the run generation and a weak lifetime token and check running/SSU2 state; `Start()` publishes all handler-visible members before creating the transports thread; `SetOnline` posts `PeerTest()` with the same fences; `IsTrustedRouter` locks before reading; the SSU2 SOCKS5 control exchange has a 30 s deadline, cancellation on success/stop and reconnect on dead ends. `test-transports-prestart-send` covers the truth table and the trusted-set race.
  - Files: `libi2pd/Transports.{h,cpp}`, `libi2pd/SSU2.{h,cpp}`, `tests/test-transports-prestart-send.cpp`.
- [x] **[SEC-035]** Correct client parser/authentication defects.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. RT-019: one shared clearnet predicate decodes IPv4-embedded IPv6 and covers CGNAT/192.0.0/24/198.18/15/240/4; the address-resolver map is mutex-guarded with copy-out before send; an undecodable `.b32.i2p` jump link is never stored; the BOB identity copy is bounded by the buffer it fills; SAM no longer reflects `SIGNATURE_TYPE` into a quoted reply. `test-proxy-auth` and `test-addressbook-merge` pin the classifier and jump-link rule.
  - Files: `libi2pd_client/{HTTPProxy.*,SOCKS.cpp,AddressBook.*,BOB.cpp,SAM.cpp}`, `tests/{test-proxy-auth,test-addressbook-merge}.cpp`.
- [x] **[TUI-015]** Correct Windows console text and pipe-recovery defects.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. RT-020: `Put` applies the documented column budget through the new `tui/TerminalText.h`; strict UTF-8 rejects overlong/surrogate/out-of-range input; a high surrogate is cleared by every non-low-surrogate event; `tui/main.cpp` uses the same decoder and width table; a squatted pipe name retries with 250 ms→5 s backoff and logs once per distinct failure. `test-tui-terminal` pins the portable helper; `test-tui-win32-pipe` pins cancel/drain, first-instance and byte-mode framing.
  - Files: `tui/{TerminalText.h,TerminalWin32.cpp,main.cpp}`, `daemon/TuiServerWin32.cpp`, `tests/{test-tui-terminal,test-tui-win32-pipe}.cpp`, `docs/TUI-WINDOWS.md`.
- [x] **[ANDROID-037]** Correct Android boot restoration and SAF UI threading.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. RT-021: a broadcast may only request a restore of a persisted non-stopped intent (and boot additionally needs the autostart marker), so it cannot overwrite an operator stop or revive an expired drain; the torrents screen reads SAF status through the service's `safWorker`; picker results and the blocked dialog are generation/`isAdded()` fenced; a null progress consumer no longer fails a valid SAF creation. New `BootResumePolicyTest` and an instrumentation test pin the policy.
  - Files: `android/app/src/main/java/**`, `android/app/src/test/java/dev/uhden/i2pd/router/BootResumePolicyTest.java`, `android/app/src/androidTest/java/**`, `docs/android-modernization.md`, `.agents/skills/openi2pd-android/**`.
- [x] **[SERVICE-015]** Audit deployment-definition consistency.
  - Priority P1; Status Implemented / static; Pending CI tests. The service checkers now derive the daemon-option allowlist from `libi2pd/Config.cpp`, require the 660 s stop budget across managers, compare the contrib/Debian tmpfiles entries and modes, resolve every OpenBSD `@sample` mirror against `share/examples`, and pin the Debian maintainer-script phases, man-page components and service-selection guards. OpenRC and runit log paths are unified to `0700`/`0600` with `umask 077`. Open: OpenRC's default `SIGTERM`/30 s versus the `SIGINT` drain (documented policy decision), the sample IRC tunnel port/key collision, static Debian postinst drift and RPM in-source `%cmake`.
  - Files: `contrib/openrc/**`, `contrib/runit/**`, `contrib/openbsd/README.md`, `tests/check-services.cmake`, `tests/check-packaging.cmake`.
- [x] **[BUILD-035]** Harden compile-free checkers and the Windows diagnostics.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `check-build-system.cmake` anchors each `add_test(NAME)` to its own `set_tests_properties` call (a neighbouring `TIMEOUT` can no longer mask a missing one), detects the two-statement fixed-temp form, accepts `RUN_SERIAL` as well as the shared resource lock, and pins `I2PD_OPENSSL_EXPECT_MAJOR`; the branch action passes the major and diagnoses missing formula/binary versions; the Windows workflow writes the MSYS2 package inventory before CTest and uses a workspace-relative version probe. `check-workflows.pl` scans composite actions too.
  - Files: `tests/check-build-system.cmake`, `build/CMakeLists.txt`, `.github/actions/{linux-openssl-build,brew-toolchain}/action.yml`, `.github/workflows/build-windows.yml`, `tools/scripts/check-workflows.pl`.
- [x] **[SEC-036]** Correct RouterInfo/Identity signature-length and artifact-binding defects.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. RT-022: `LocalRouterInfo::CreateBuffer` sizes the signature with the identity but signed with the offline/transient signer, so a longer transient wrote past the 4096-byte buffer; it now refuses an offline/foreign length, signs in scratch storage and rejects an all-zero signature. `ClientDestination::CreateNewLeaseSet` refuses an offline or mismatched LS1 signer for the same reason. `SaveToArtifact` binds the requested name to the parsed identity hash; `IdentityEx` clears the previous standard keys/hash and drops the extended length with its storage on failure. Regressions: offline-signer refusal, artifact-name negatives.
  - Files: `libi2pd/{RouterInfo.*,Identity.*,LeaseSet.cpp,Destination.cpp}`, `tests/test-routerinfo-update-transaction.cpp`.
- [x] **[LS-126]** Keep the LeaseSet2 encrypted outer layout after decryption.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. RT-023: an immutable outer-layer marker now drives `Update()` and `ExtractPublishedTimestamp()` instead of the overwritten `m_StoreType`; readers must check `IsValid()` before reading the buffer/store type. `test-leaseset-encrypted-freshness` pins freshness and re-parsing of a decrypted type-5 record.
  - Files: `libi2pd/LeaseSet.{h,cpp}`, `tests/test-leaseset-encrypted-freshness.cpp`.
- [x] **[SEC-037]** Correct SAM/I2CP/tunnel session lifecycle and secrecy defects.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. RT-024: unrecognised SAM control lines are logged by length/field count only (a tab-separated `SESSION CREATE ... DESTINATION=` no longer writes private keys); `SESSION ADD`/`REMOVE` apply the shared name rule and quoted replies are sanitized; an all-invalid legacy `accesslist` now denies instead of opening the tunnel; `I2CPDestination::m_Owner` is mutex-guarded with shared copies and the unguarded `AddRoutingSession` is skipped without an owner; `DESTROY SESSION` flushes the terminal status before closing under the reply deadline; `I2PServerTunnel::m_Resolver` is mutex-guarded with a stale-completion fence. Regressions: SAM diagnostic/name rule, legacy accesslist, tunnel resolver stop/start.
  - Files: `libi2pd_client/{SAM.*,I2CP.*,I2PTunnel.*,I2PTunnelAccessFilter.*,ClientContext.cpp}`, `tests/{test-sam-control-framing,test-i2ptunnel-filter,test-i2ptunnel-stop}.cpp`.
- [ ] **[CONC-031]** Add acceptor ownership tokens to streaming destinations.
  - Priority P1; Status Partially implemented / static; Pending CI compilation; Pending CI tests. `StreamingDestination::SetAcceptorWithToken`/`SetAcceptorPolicy`/`RemoveAcceptor(token, clearOwnerPolicy)` now bind persistent acceptors and their admission/HTTP/rejection policy to a monotonic owner token; `I2PServerTunnel` and SAM STREAM FORWARD/ACCEPT revoke only their exact registration and never clear a successor. Tests cover takeover, stop/restart, stale tokens, rollback and armed acceptors. Residual: access-filter file I/O on the SYN path, `RunnableI2CPDestination::Stop` double-stop/detach, and `SendMessageStatusMessage` dropping nonce 0.
- [x] **[BUILD-036]** Correct the `4f76f65f` compile, script-policy and branch-verifier failures.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Runs 41359789894 (Linux OpenSSL 3.x), 41359792345 (Linux OpenSSL 4.x), 41359794983 (Linux and Android), 41359799518 (OpenBSD), 41359802036 (Fuzzing), 41359804259 (Packaging) and 41359797195 (Windows MSYS2) were read on SHA `4f76f65f`. CE-070: `RouterInfo.cpp` passed `IdentHash::data()` (const) as the writable `SHA256()` output; hash into a local array and `memcmp`. CE-071: `while(TRUE)` in `check-build-system.cmake` is false under CMake's CMP0012 OLD in `cmake -P` (the packaging service job), so the test-registration scan skipped and reported "registers no tests"; use `while(1)`. CI-003: the branch action called plain `brew` after the toolchain action's shell-local `brew shellenv`, so both OpenSSL lanes misreported a missing formula and never built; resolve the Homebrew binary explicitly. CW-010: the Android guard compiles out `DetectDataDir`'s only use of `isService`; mark it `[[maybe_unused]]`. Android/OpenBSD/Windows/Fuzzing/Packaging later targets remain unverified because each job stopped at CE-070.
  - Files: `libi2pd/RouterInfo.cpp`, `libi2pd/FS.cpp`, `tests/check-build-system.cmake`, `tests/check-binary-version.cmake`, `tools/test-tools-regressions.cmake`, `.github/actions/linux-openssl-build/action.yml`, `docs/ci/*`, `AGENTS.md`, owning skills.
  - Validation: compile-free checkers, workflow/action lint, Doxygen fixture checks and docs links pass; no compiler, CTest, sanitizer, package or workflow run. Every correction is Pending CI compilation/tests.
- [x] **[CI-005]** Repair the compile-free consumers of the split workflows.
  - Priority P0; Status Implemented / static; Pending CI tests. After `37d258de` deleted `build.yml`/`fuzz.yml`, `tests/check-tools-inventory.cmake` still read the missing file and `tools/tests/perl-portability.t` still asserted both paths existed; either would fail the new `Validation` lane before a build. The tool inventory now reads `build-linux.yml`, and the portability consumer list names the three split workflows plus the two OpenSSL branches. APK assertions no longer pipe large producers into `grep -q` under `pipefail`; `brew outdated` checks its status before comparing; the merged fuzz job budget matches its steps; `check-workflows.pl` validates declared inputs and job ownership; Android Javadoc has its static checker and the Windows TUI version probe is bounded (CI-004).
  - Files: `tests/check-tools-inventory.cmake`, `tools/tests/perl-portability.t`, `.github/workflows/*`, `.github/actions/brew-toolchain/action.yml`, `tools/scripts/check-workflows.pl`, `docs/ci/*`.
- [x] **[SEC-038]** Correct SAM parameter logging, partial base32 and NAT64 classification.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. RT-025: `SESSION ADD`/`REMOVE` logged the whole parameter list before refusing `DESTINATION` (private keys could reach the debug log) and `PING` echoed client text; both log only a length now. A short `.b32.i2p` jump link accepted a partial hash decode and published indeterminate index bytes; require exactly 32 bytes. The proxy now refuses private `64:ff9b::/96` NAT64 targets and the local-use `64:ff9b:1::/48` while allowing public NAT64. `I2CPDestination::GetOwner` was renamed `GetSessionOwner` to stop hiding `GarlicDestination::GetOwner`. Regressions extend the address-book merge and proxy-auth tests.
  - Files: `libi2pd_client/{SAM.cpp,AddressBook.cpp,HTTPProxy.cpp,I2CP.*}`, `tests/{test-addressbook-merge,test-proxy-auth}.cpp`.
- [ ] **[TEST-040]** Execute the preventive regressions of the 2026-11-01 audit.
  - Priority P1; Status Pending CI tests. The channel refusal/recovery, descriptor-free log sink, stale-drain budget, Transports generation/race, admin-queue stop, Windows text policy, proxy classifier, jump-link, torrent transactionality, Android boot-policy, RouterInfo offline-signer/artifact, LeaseSet2 outer-layout, SAM diagnostic/name and tunnel-resolver regressions are implemented but no manual lane has run them. Required: Linux OpenSSL 3/4 (GCC+Clang), OpenBSD, Windows MSYS2, ASan+UBSan, TSan, Android instrumentation. Do not claim any of them passed until that dispatch and log review exist.
- [x] **[BUILD-033]** Split the Linux build matrix into OpenSSL 3.x and 4.x branch workflows.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. New `build-linux-openssl3.yml` and `build-linux-openssl4.yml` (manual `workflow_dispatch` only) each run a GCC/Clang matrix against the latest Homebrew `openssl@3`/`openssl@4` bottle. `.github/actions/brew-toolchain` gained an `openssl` input so the branch is selected explicitly; the shared `.github/actions/linux-openssl-build` verifies formula == installed binary and the claimed major, then builds, runs full CTest, the focused subsets, the label inventory, the Perl checks and uploads evidence. The former `linux`, `linux-openssl-3` and source-built `openssl-pinned` jobs are removed from `build.yml`, which keeps Android, install-components, interop, sanitizers, source-docs, skills-static and opt-in Perl quality. `check-workflows.pl` now requires both branch workflows, their Homebrew formula, and rejects `openssl.org/source`/`OPENSSL_SHA256`/`OPENSSL_PIN` anywhere.
  - Files: `.github/workflows/{build-linux-openssl3,build-linux-openssl4}.yml`, `.github/actions/brew-toolchain/action.yml`, `.github/actions/linux-openssl-build/action.yml`, `.github/workflows/build.yml`, `tools/scripts/check-workflows.pl`, `docs/{ci,testing}.md`, `.agents/skills/openi2pd-{ci,build}/{SKILL.md,references/*}`, `AGENTS.md`, `TODO.md`/`ROADMAP.md`/`PROGRESS.md`.
  - Validation: `check-workflows.pl` passes with 8 workflows and the new branch contract; docs links/nav and the agent-knowledge validator pass. No workflow was dispatched; the two branch lanes remain Pending CI.
- [x] **[BUILD-032]** Correct the executed-suite and Windows containment failures of the `dc5540ae` batch.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Runs 41248772071 (Linux/Android), 41248774956 (Windows), 41248777820 (OpenBSD), 41248780574 (Fuzzing, success), 41248783388 (Packaging, success) and the `c1125a75` documentation rerun 41249881405 were read. Fixed: `test-privsep-worker-identity` `subspan` on a vector plus platform-only unused locals (blocked all Linux/OpenBSD/sanitizer jobs, CE-066); duplicate Doxygen `@param` from declaration+definition (CE-067, checker extended); RouterInfo SSU2 `pq` written as one value (TF-038); ELS2 fixture geometry (TF-039); tunnel endpoint capacity-vs-declared-length guard (TF-040); transactional tracker peers (TF-041); SAM/VersionComparator and digest-`nc` test vectors (TF-036/037); `i2pbase64` quartet padding, path-independent routerinfo usage and stale tool regression needles (TF-042); Windows `PROC_THREAD_ATTRIBUTE_*` value lifetime, `FreeSid` for AppContainer profile SIDs, nested-job UI restriction policy with a bounded job-less retry (RT-007..RT-009, TF-043); `--version`/`--help` answered before daemon/GUI initialization with an authoritative command line and inherited-handle banner (RT-010, TF-034).
  - Files: `tests/test-privsep-worker-identity.cpp`, `privsep/WindowsIpc.*`, `privsep/WindowsIsolation.cpp`, `privsep/WindowsSupervisor.*`, `libi2pd/{Config.h,Config.cpp,RouterInfo.cpp,LeaseSet.cpp,TunnelEndpoint.*,Crypto.cpp}`, `libi2pd_client/{SAM.h,Torrents.*}`, `daemon/i2pd.cpp`, `tools/{i2pbase64.cpp,test-tools*.cmake}`, `tools/scripts/check-doxygen-params.pl`, `tests/**` (SAM, proxy-auth, SSU2, ELS2, tunnel endpoint, torrents, Windows privsep), `tests/check-binary-version.cmake`, `tests/check-build-system.cmake`, `docs/ci/*`, `docs/source-documentation.md`, `docs/development/perl-migration.md`, `docs/tools/*`, owning skills.
  - Validation: compile-free checkers, enhanced Doxygen scanner (0 findings), 43 maintenance fixtures, Perl suites, docs links/nav, workflows and `git diff --check` pass. No compiler, CTest, Gradle, Doxygen, package or workflow run; every correction is Pending CI compilation/tests.
- [x] **[BUILD-031]** Correct the first executed-suite failures of the `63c42ca4` batch.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Runs 41232673150 (Linux/Android), 41232676139 (Windows), 41232678782 (OpenBSD), 41232681811 (Fuzzing, success) and 41232685065 (Packaging) were read. This batch executed the newly added suites for the first time: 25 distinct assertions, 4 process aborts and 3 null-`io_context` segfaults were root-caused and fixed. Product fixes: `Transports` pre-`Start()` send guard; zero-hop outbound creation/recreation without an inbound tunnel; `TunnelEndpoint` checksum-IV capacity guard; `AddressBook` explicit `.b33` label; case-insensitive HTTP upgrade token; origin-form `Host` port default; tracker failure-ladder scheduling; X25519 all-zero scalar rejection; IPC direction registry and terminal restart budget; `routerinfo`/`firewall` reserved-range and reserved-word policy; keyinfo all-or-nothing output and optional b33 batch. Test/tooling fixes: canonical artifact names, `DetectDataDir` in the direct-fallback fixture, address-validity assertions, tribool reads, SAM duplicate assertion, digest nonce ordering, shared-identity retention, exact incomplete-message counts, MSVC rejected-hello race, non-Android man-page install, LF `.gitattributes`, Windows-safe path/stream checkers, `sudo` package lifecycle checks, bounded `i2pd-version` driver. CE-055..CE-064, RT-004..RT-006 and TF-001..TF-035 record the evidence. Still open: `test-ssu2-control-plane`, `test-leaseset-encrypted-freshness` (diagnostics prepared, `CI failure`) and the Windows `i2pd --version` launch hang.
  - Files: `libi2pd/{Transports,TunnelEndpoint,TunnelPool,RouterInfo,Crypto,CryptoKey}.{cpp,h}`, `libi2pd_client/{AddressBook,HTTPProxy,I2PTunnelHTTP,Torrents}.{cpp,h}`, `privsep/{Protocol.h,Supervisor,WindowsIpc,WindowsSupervisor}.*`, `tools/*.cpp`, `tools/{firewall.hpp,common/key.hpp}`, `android/app/src/main/java/dev/uhden/i2pd/router/*.java`, `android/tools/check-android-javadoc.pl`, `build/CMakeLists.txt`, `.gitattributes`, `.github/workflows/packaging.yml`, `tests/**`, `docs/ci/{COMPILATION-ERRORS,COMPILATION-WARNINGS,COMPILATION-PATTERNS,RUNTIME-ERRORS,TEST-FAILURES,REGRESSION-PATTERNS}.md`, `docs/tools/*.md`, `docs/{source-documentation,development/perl-migration}.md`, owning skills.
  - Validation: compile-free checkers, Perl suites, docs links/nav and `git diff --check` pass. No compiler, CTest, Gradle, Doxygen, package or workflow run; every correction remains pending a manual dispatch on the corrected revision.
- [ ] **[TEST-023]** Run the static-build audit regressions on the corrected revision.
  - Priority P0; Status Pending CI compilation; Pending CI tests.
  - Prepared: `test-boost-linkage` (torrent-enabled), qualified/global locale helper coverage, corrected torrent engine and Linux IPC assertions; installed consumer calls both compiled Boost APIs; MSYS2 enables hardening. Android toolchain/JNI validation remains pending without a source correction in this pass.
  - No tests executed; old/no-Landlock-header matrix coverage and kernel enforcement evidence remain outstanding.
- [ ] **[ANDROID-017]** Review the separate native Starting-state lifecycle concern.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests.
  - Files: `android/app/src/main/cpp/DaemonAndroid.cpp/.h`, `DaemonLifecycle.h`, `tests/test-android-daemon-lifecycle.cpp`. The outer transition owns Starting/Running publication; the adapter invokes the actual daemon start without treating its caller's Starting state as a duplicate. NativeCallGuard serialization stays in place. Prepared host regression covers start invocation, re-entry, rejection and failure/exception rollback; JNI/device restart evidence remains pending. Partial initialization unwind is ANDROID-018.
- [ ] **[ANDROID-018]** Make failed native initialization unwind its completed phases before retry.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. `Daemon::init()` now records logging, crypto, router storage and router-context acquisition before each operation and unwinds false/throw paths in reverse. Context async persistence drains before storage revocation; logging resets to stdout after stopping. Prepared failure-injection and log-lifecycle regressions cover the seams; production callback/JNI/device evidence remains pending. Fail-closed storage selection and native-call serialization are preserved. Files: `daemon/Daemon.*`, `daemon/DaemonInit.h`, `libi2pd/RouterContext.*`, `tests/test-daemon-init-rollback.cpp`. Irreversible sandbox/config/filesystem effects are not rolled back.
- [ ] **[TEST-011]** Add torrent control/protocol/TUI unit and integration tests to CTest.
  - Priority P0; Status Protocol/bencode tests implemented; control/TUI integration pending.
- [ ] **[TEST-012]** Add malformed/truncated/oversized torrent and path/symlink tests, plus RPC limit/auth tests.
  - Priority P0; Status Bencode/path tests implemented; RPC integration pending.
- [ ] **[TEST-014]** Register `test-protocol-bounds` and `fuzz-protocol-bounds`; cover IdentityEx/LeaseSet truncation, I2NP bounds and NTCP2/SSU2 malformed paths.
  - Priority P0; Status Test/fuzzer sources added and CMake registered; execution deferred to CI.
- [ ] **[TEST-013]** Run Perl regression tests and compare old Python/Perl outputs where a fixture is available.
  - Priority P1; Status Prepared / static; the expanded suite now includes proxy/idempotence, portability and install-layout tests. Historical 54-test result predates the current tree; no Python comparison is possible because Python is not a target dependency. CI execution pending.

## Known defects / findings not yet fixed

- [x] **[DEF-001]** Non-atomic tunnel/router status fields read by TUI (data race under C++ memory model).
  - Status Implemented / static; RouterContext/TunnelBase status/creation fields are atomic; TSan stress test still required.
- [x] **[DEF-002]** No dynamic tests for SU3 malformed input; add fixture.
  - Status Implemented / static; `tests/test-su3-bounds.cpp` registered; not compiled/run.
- [ ] **[DEF-003]** Android Java source compiles with Java 25; APK/JNI/Lint/device tests are deferred to CI.
  - Status Pending CI; historical compiles predate the latest JNI/lifecycle edits.
- [ ] **[DEF-004]** `routerinfo` firewall backends not yet dynamically syntax-checked.
- [ ] **[DEF-005]** Full Java I2P differential audit not yet performed.
  - Status: historical 2.13.0 third static pass added NET-155..NET-161/LS-119..LS-121/DB-113..DB-114/RS-101/SAM-110/DG-105/STR-104/CRY-202..CRY-203. Current comparison target is 2.14.0; NET-026 tracks the new review. The 2026-10-20 parity continuation added `.agents/audits/feature-parity/FEATURE-PARITY.md` and PARITY-001..PARITY-008; no dynamic Java/C++ test or build executed.
- [ ] **[DEF-006]** Android manifest still allows cleartext? Removed; verify merged manifest.
- [ ] **[DEF-007]** `tools/vain` raw key-buffer arrays were replaced with zeroing RAII ownership, jthread joins and checked serialization/error paths.
  - Status Implemented / static only; ASan/TSan and one-character search pending.
- [ ] **[DEF-008]** `famtool` family certificate/private-key handling needs deeper review.
- [ ] **[DEF-009]** Core process still combines network, filesystem and long-term keys; logging, opt-in router persistence and opt-in torrent payload storage are separated.
- [x] **[DEF-010]** Log worker is owned by a separate supervisor process with bounded restart and an explicit logger queue quota.
  - Status Implemented / static, CI pending; the log queue is capped at 8192 records with 8192-byte record truncation and a dropped-record counter; supervisor restart has exponential backoff, an eight-attempt cap and a stable-period reset. `test-log-lifecycle` is prepared for manual CI.
- [ ] **[DEF-011]** Torrent control/TUI/web removal is implemented statically; dynamic TUI/engine/RPC validation is pending.
- [ ] **[DEF-012]** Torrent network/storage process separation is not implemented; the monolithic daemon remains a residual risk.
- [ ] **[DEF-013]** Perl `i2pdctl` migration and HTTPS fallback need dynamic validation on OpenBSD/Linux.
- [ ] **[DEF-014]** Android Java 25 source compiled before the latest JNI/lifecycle/FGS edits; APK/JNI/resource-link/Lint and device behavior remain unvalidated; see H section.
- [x] **[DEF-016]** `Transports::Start()` after `Stop()` does not call `io_context::restart()`; restart may spin.
  - Status Implemented / static; `Start()` restarts a stopped `io_context`; dynamic restart test pending.
- [ ] **[DEF-017]** Torrent `Piece::m_Data` is still shared by the network and disk threads; a per-piece mutex now guards the buffer, block map and flags, but there is no single-owner immutable-buffer handoff yet.
  - Status Partially fixed / static; partial-block rejection, zeroed buffers, loading gate and per-piece locking added. `test-torrents-concurrency` is prepared for TSan; no ASan/TSan run exists.
- [ ] **[DEF-018]** Torrent filesystem paths needed component-wise no-follow handling, and some Windows hard-link/rename TOCTOU windows remain.
  - Status Partially fixed / static; anchored `openat`/`O_NOFOLLOW` helpers, bounded exact I/O and symlink-resistant rename/delete checks added. Windows reparse/hard-link/rename races and service-thread offload remain open.
- [ ] **[DEF-019]** DHT raw-datagram responses are correlated only by a 16-bit transaction ID and are unauthenticated; spoofing can influence routing/announce state.
  - Status Confirmed, unfixed; I2P-only traffic preserved. Needs protocol-level authenticity or stricter correlation.
- [ ] **[DEF-020]** Android JNI C++ allocation exceptions can still cross outer JNI boundaries; ordinary UTF-8 is now converted to UTF-16 instead of being passed to `NewStringUTF`.
  - Status Partially fixed / static; a malformed/4-byte/NUL string test and on-device run remain pending. See SEC-010.
- [ ] **[DEF-021]** Windows pipe name can be pre-created before the daemon starts (TUI availability), and same-UID Windows/Unix clients remain inside the documented trust boundary.
  - Status Confirmed, residual; dynamic Windows cross-user and pipe-squat tests pending.
- [ ] **[DEF-022]** SSU2 retains the legacy `GetSSU2Sessions(SSU2Sessions&)` reference form; the new copy-returning overload is safe, but callers must wait on the legacy future.
  - Status Confirmed, compatibility retained; no in-tree caller of the legacy form. Also verify the blocking `Stop()` future does not deadlock on the service thread.
- [ ] **[DEF-023]** NTCP2 control frames (`RouterInfo`/termination) are dropped if a data write is already in flight; the new guard prevents stream interleaving but has no queued/retry path.
  - Status Fixed / static; `m_PendingRouterInfo` and `m_PendingTerminationReason` queue control work to `HandleNextFrameSent`; termination close is completion-driven. Dynamic interleaving/termination test pending.
- [ ] **[DEF-024]** `RunnableService` destruction/stop from its own worker thread still needs an explicit self-join contract; some service timer/socket callbacks are not executor-owned.
  - Status Partially fixed / static; run flags are atomic, start/stop is serialized and NTP/SSU2 shutdowns are bounded. I2CP defers its own join locally; a generic self-join contract and TSan/restart matrix remain pending.
- [x] **[DEF-025]** `Log::SetTimeFormat`/`m_TimeFormat` were unsynchronized.
  - Status Implemented / static; format access is mutex-protected and timestamps are formatted from a snapshot; CI pending.
- [ ] **[DEF-026]** `Tunnels`/`NetDb`/`RouterContext` restart paths are only partially reinitialized; normal daemon CLI does not restart, but Android/test restart may expose stale state.
  - Status Partially fixed / static; Tunnel/Timestamp/NTP/RouterContext service and NetDb lifecycles now expose explicit cleared/restartable state. CONC-012 additionally closes tunnel/netDb queue admission and drains stopped-generation traffic; NetDb throttle maps now reset. Full Android/daemon restart matrix and stale-timer/socket checks remain pending.
- [ ] **[DEF-027]** `TorrentsTunnel` has no complete self-owned teardown; teardown is now marshalled to the service with a bounded wait and the destructor joins the disk worker, but timer/disk handlers still capture raw `this`.
  - Status Partially fixed / static; requires a weak token/full lifecycle guard and CI lifecycle tests.
- [ ] **[DEF-028]** Garlic accepts up to the protocol-sized authenticated tag set per message with no additional cap; a compromised destination can force large tag churn.
  - Status Fixed / static; `MAX_INCOMING_ELGAMAL_TAGS` and `MAX_INCOMING_ECIES_TAGS` plus a four-NEXT_KEY payload cap now bound the work. Dynamic tag-budget test pending.
- [ ] **[DEF-029]** Some OpenSSL AEAD/HKDF/BN wrapper paths still ignore return codes or narrow `size_t` to `int`; calls are currently used with bounded buffers.
  - Status Confirmed, residual; needs compiler/OpenSSL-version matrix and targeted error injection.
- [ ] **[DEF-030]** `SSU2Session::SendData` uses `0` both as failure and as the first valid packet number; a failed send can be mistaken for packet 0.
  - Status Fixed / static; `SendData` returns `bool` and an out-parameter packet number; all send/retransmit call sites only store successful packets. Dynamic loss test pending.
- [ ] **[DEF-031]** SSU2 peer-test messages 5/6/7 rely on nonce-derived connection IDs and the intro key without additional origin authentication.
  - Status Partially mitigated / static; source endpoint, reserved-range and ban checks now gate out-of-session PeerTest; nonce/ConnID binding remains protocol-defined. Dynamic abuse test pending.
- [ ] **[DEF-032]** `SSU2Session::CreateAckBlock` may under-ACK when cached ranges are clamped to a smaller caller buffer; currently safe but not dynamically interop-tested.
  - Status Fixed / static; NACK-only range generation, cache invalidation, bounds and `acnt`/range guards added; Java differential ACK test pending.

## T. Memory-safety and concurrency audit (2026-10-18)

All items below are **implemented by static analysis** and remain pending
compilation, sanitizer, fuzz, platform and integration validation. See
`docs/security/memory-safety-2026.md` for causes, exploit conditions and
residual risks.

- [ ] **[MEM-001]** Restrict out-of-session SSU2 PeerTest payload blocks and reject forged data-phase blocks.
  - Priority P0; Status Implemented / static; `SSU2OutOfSession.*`, `SSU2Session.*`; policy regression in `test-ssu2-control-plane`; live forged packet/MSan pending.
- [ ] **[MEM-002]** Serialize NTCP2 shutdown on the service executor and wait before stopping the IOService.
  - Priority P1; Status Implemented / static; `NTCP2.cpp`; TSan/ASan shutdown stress pending.
- [ ] **[MEM-003]** Bound Ratchet NEXT_KEY work and incoming ECIES/ElGamal tag maps.
  - Priority P0; Status Implemented / static; `ECIESX25519AEADRatchetSession.cpp`, `Garlic.cpp`; tag-budget and ASan tests pending.
- [ ] **[MEM-004]** Remove the ECIES tag-map iterator invalidation across callbacks.
  - Priority P1; Status Implemented / static; `Garlic.cpp`; debug-STL rehash regression pending.
- [ ] **[MEM-005]** Validate padding-clove capacity and abandon oversized batches.
  - Priority P2; Status Implemented / static; `ECIESX25519AEADRatchetSession.cpp`; near-limit ASan test pending.
- [ ] **[MEM-006]** Keep an owning RouterInfo buffer snapshot during DatabaseStore serialization.
  - Priority P0; Status Implemented / static; `I2NPProtocol.cpp`; snapshot assertion in `test-routerinfo-update-transaction`; concurrent TSAN test pending.
- [ ] **[MEM-007]** Publish remote LeaseSet replacements copy-on-write instead of mutating reader-visible objects.
  - Priority P0; Status Implemented / static; `Destination.cpp`; concurrent update/read TSAN and functional replacement tests pending.
- [ ] **[MEM-008]** Lock NetDb own-router/floodfill startup mutations against the request thread.
  - Priority P1; Status Implemented / static; Start() now uses locked counts and ResetRemoteRouterInfos is fenced by m_AcceptUpdates; Start/Stop/lookup TSAN stress pending.
- [ ] **[MEM-009]** Validate `router.keys` size, read, parse and public identity before use.
  - Priority P1; Status Implemented / static; `RouterContext.cpp`; corrupt/truncated-key fixture pending.
- [ ] **[MEM-010]** Validate TunnelTest clove length before reading msgID/timestamp.
  - Priority P2; Status Implemented / static; `RouterContext.cpp`; truncated clove regression pending.
- [ ] **[MEM-011]** Reject I2CP RECONFIGURE SESSION before the destination exists.
  - Priority P0; Status Implemented / static; `I2CP.cpp`; first-message integration test pending.
- [ ] **[MEM-012]** Keep DatagramSession alive across asynchronous LeaseSet requests.
  - Priority P0; Status Implemented / static; `Datagram.cpp`; destroy-during-request ASan test pending.
- [ ] **[MEM-013]** Use owning callbacks and null checks in HTTP proxy resolver/connect paths.
  - Priority P0/P1; Status Implemented / static; `HTTPProxy.cpp`; reload/stop during DNS ASan test pending.
- [ ] **[MEM-014]** Do not stop/delete a SAM destination still shared by another session or tunnel.
  - Priority P0 impact; Status Implemented / static; `SAM.cpp`; two-session lifecycle test pending.
- [ ] **[MEM-015]** Reject partial/misaligned torrent blocks, zero piece buffers, bound piece block maps, serialize DHT query removal and prevent serving loading pieces.
  - Priority P0/P1; Status Implemented / static; `Torrents.cpp/.h`, `TorrentsDHT.cpp`; partial-block regression in `test-torrents-security`; parser budget/TSAN/live peer tests pending.
- [ ] **[MEM-016]** Fix SCM credential PID comparison, ancillary alignment and fdopen ownership; initialize daemon PID state.
  - Priority P1/P2; Status Implemented / static; `privsep/Channel.cpp`, `LogWorker.cpp`, `daemon/Daemon.h`; Linux IPC/UBSan/fd tests pending.
- [ ] **[MEM-017]** Add exception boundaries to Android JNI entry points and make client Stop/Reload null-safe.
  - Priority P0/P1; Status Implemented / static; `i2pd_android.cpp`, `ClientContext.cpp`, `DaemonAndroid.cpp`; instrumentation/device tests pending.
- [ ] **[MEM-018]** Re-run ASan+UBSan, TSan, fuzzing, OpenBSD/Windows/Android and live-peer tests after the memory-safety corrections.
  - Priority P0; Status Pending CI; no current uncommitted result is claimed.
- [ ] **[MEM-019]** Serialize RouterContext address/property/caps/MTU/floodfill mutators with signed-buffer rebuilds.
  - Priority P1; Status Implemented / static; `RouterContext.cpp/.h`, `GetRouterInfoProperty()`; `test-routercontext-update-race`; TSan and remaining live-object readers pending.
- [ ] **[MEM-020]** Harden torrent filesystem paths against traversal, symlink/reparse points and TOCTOU.
  - Priority P0; Status Implemented / static; `Torrents.cpp/.h`, `TorrentsTunnel.cpp`; `test-torrents-security`; Windows/hard-link/rename residual risks documented.
- [ ] **[MEM-021]** Add a bounded, read-only TUI configuration snapshot with no secret or raw-file exposure.
  - Priority P2; Status Implemented / static; `TuiProtocol.h`, `TuiServerCommon.cpp`, `tui/main.cpp`; protocol vectors prepared; runtime pending.
- [ ] **[MEM-022]** Broaden per-tool and IPC regression coverage without weakening credential checks.
  - Priority P1/P2; Status Implemented / static; `tools-regressions`, `test-privsep-linux-ipc`; CI execution pending.
- [ ] **[MEM-023]** Enforce the SSU2 per-message block whitelist and independent pre-auth guards for PeerTest, Address and I2NP handlers.
  - Priority P0; Status Implemented / static; `SSU2Session.*`, `SSU2OutOfSession.*`; `test-ssu2-preauth`, `fuzz-protocol-bounds`; CI and forged-packet/ASan validation pending.
- [ ] **[MEM-024]** Bound SSU2 token, recently-connected and PeerTest caches; support and validate multi-fragment SessionConfirmed.
  - Priority P1; Status Implemented / static; `SSU2.cpp/.h`, `SSU2Session.cpp`; fragment/loss tests pending.
- [ ] **[MEM-025]** Fix ECDSA P-521 DER sizing, checked AES wrappers, low-order X25519, ECIES coordinate capacity and lazy crypto caches.
  - Priority P0/P1; Status Implemented / static; `Signature.*`, `Crypto.*`, `ECIESX25519AEADRatchetSession.cpp`, `Ed25519.cpp`, `Gost.cpp`; P-521/AES/X25519 regressions and `fuzz-signature-der` prepared; CI pending.
- [ ] **[MEM-026]** Give torrent pieces a mutex-guarded state machine, rebuild corrupt complete pieces and check peer frame prefixes before storing lengths.
  - Priority P0/P1; Status Implemented / static; `Torrents.cpp/.h`; `test-torrents-security`, `test-torrents-concurrency`; TSan/CI pending.
- [ ] **[MEM-027]** Marshal torrent teardown to the service and join the disk worker without blocking the caller indefinitely.
  - Priority P1; Status Implemented / static; `TorrentsTunnel.*`; restart/TSan tests pending.
- [ ] **[MEM-028]** Serialize I2CP session creation/termination, SAM accept/write queues and ClientContext destination snapshots.
  - Priority P0/P1; Status Implemented / static; `I2CP.*`, `SAM.*`, `ClientContext.*`; `test-i2cp-session-lifecycle`, `test-sam-stream-lifecycle`, `test-clientcontext-registry`; CI pending.
- [ ] **[MEM-029]** Add the common JNI exception frontier, serialized daemon calls and immutable RouterInfo status snapshots.
  - Priority P0/P1; Status Implemented / static; `android/app/src/main/cpp/*`; JNI/device validation pending.
- [ ] **[MEM-030]** Remove the zero-hop TunnelPool self-deadlock and serialize tunnel restart/latency/TCSR state.
  - Priority P0; Status Implemented / static; `TunnelPool.*`, `Tunnel.*`, `TransitTunnel.*`; `test-tunnelpool-*`, `test-tunnels-restart`; TSan/CI pending.
- [ ] **[MEM-031]** Serialize timestamp/NTP, RouterContext service/static-key, NetDb and Logger lifecycle transitions.
  - Priority P1; Status Implemented / static; `Timestamp.*`, `util.*`, `RouterContext.*`, `NetDb.*`, `Log.*`; lifecycle regressions prepared; CI pending.
- [ ] **[MEM-032]** Bound IPC sends/TUI clients and child reaping with absolute deadlines.
  - Priority P1; Status Implemented / static; `privsep/Channel.cpp`, `privsep/Worker.*`, `daemon/TuiServer*`; Linux IPC/child tests pending.

## I2PSnark native parity continuation (2026-10-19)

Reference and full functional/protocol inventory: `docs/torrent/snark-compatibility.md`.
Existing task IDs remain open until their manual CI verification passes. The
current continuation began from clean HEAD `0cf32519`; no current local result
is dynamically validated. No local builds/configuration/tests or commits/push.

- [ ] **[SNARK-001]** Magnet, v1 metadata and full disk creation.
  - Priority P0; Status implemented by static analysis; pending CI compilation; pending CI tests.
  - Preserves multitracker magnets, exact infohashes, BEP 12 tiers and private-swarm guards. `TorrentsCreator` now enumerates/hashes incrementally with no-follow bounds, automatic/explicit piece sizes, cancellation and progress. `TORRENT-CREATE-V1` carries tracker tiers/privacy; TUI n/N/K and native Android root creation are connected.
  - Public creation with no tracker now inherits the tunnel's common endpoints; private creation without a tracker is rejected before hashing. Pending: live Java exchange, filesystem mutation/failure injection, fully empty payload policy, nested-root session persistence and source snapshot semantics. Pure v2 unsupported; hybrid v1 projection is not BEP 52 validation.
- [ ] **[SNARK-002]** I2P tracker administration and exact endpoint membership.
  - Priority P0; Status implemented by static analysis for paused add/remove in TUI and Android; pending CI compilation; pending CI tests.
  - Exact endpoint membership and explicit empty lists survive persistence; private swarms cannot use unrelated common trackers. Announce paths now reject paused/state-loading torrents and late started announces after a pause.
  - A primary `announce` outside a non-empty `announce-list` is normalized into tier 0; private torrents expose a fixed tracker policy and reject administration. Tracker snapshots expose tiers. Malformed/non-200/transport failures now back off with bounded error text; success without an interval re-bases it; tracker peers expire; datagram transaction IDs avoid collisions and validate the local reply port. A dispatched announce preserves the failure ladder instead of overwriting it with the advertised interval; HTTP announces are single-flight per `(torrent, slot)`, capped at 16, and share one 8-second deadline for write and response; registry slots are reference counted, reused lowest-free-first and never renumbered, while common slots are never recycled. Pending: BEP 12 ordered failover/shuffling (do not change the default before a verified Java comparison), persistence acknowledgements and crash/failure testing. Test: `test-torrents-tracker-dispatch` prepared.
- [ ] **[SNARK-003]** I2P DHT and PEX interoperability/security.
  - Priority P0; Status implemented by static analysis; pending CI compilation; pending CI tests.
  - Opaque present-empty tokens, secure transactions/NID binding, raw source-port checks, seed/noseed filtering, global XOR selection, per-origin budgets, enforced retry bounds and immediate correlated error progression are in source. Complete PEX/DHT dictionaries and private/stopped guards preserved.
  - This increment adds 60 s DHT query lifetimes, authenticated-response failure clearing, replies from full foreign buckets, k-node/64-value response caps, infohash-bound and capacity-evicted tokens, safe/atomic DHT state names, capped loads, load-before-receiver ordering, PEX receive budgets/zero filtering, established-only PEX sends, write-once positive extension IDs, private metadata suppression and throttled DHT hints. Metadata that reveals a private swarm now purges served peers, our rendezvous identity, issued tokens and outstanding get_peers queries, and a bounded private-hash set refuses later inbound get_peers/announce_peer; a removed private hash stays unservable. The continuation adds a service-thread queue for repliable datagrams, a bounded FIFO token store with a per-node quota, a two-node-per-destination routing cap, a global raw-frame budget, periodic state save, DHT port clamping, error-reply failure marking, dual nodes/values parsing and a side-effect-free KRPC frame decoder. PEX/BEP 10 now reject repeated handshakes, suppress private metadata_size, track whether a remote bitfield was received before calling it a seed, tolerate an unrelated rport, and enforce per-torrent PEX/DHT budgets; PEX/DHT candidates use a bounded per-torrent table with per-origin TTL and retry backoff. State names/paths are I2P-only and no clearnet/public-DHT fallback exists.
  - Pending: BEP 5 announce `port`/`implied_port` parity, live Java trackerless exchanges, adversarial churn, seed outgoing connection policy and process-separated DHT persistence. Prepared but unexecuted: `test-torrents-dht-protocol`, `test-torrents-pex`, `fuzz-torrents-krpc` and `fuzz-torrents-extensions`.
- [ ] **[SNARK-004]** Opt-in interoperable comments/ratings.
  - Priority P1; Status implemented by static analysis for negotiated exchange, bounded per-peer budgets, store/moderation/statistics and native control persistence; pending CI compilation; pending CI tests.
  - TUI Comments/c/C/H and Android controls connected. Disabled by default; private torrents suppress exchange and omit `ut_comment` entirely. Bencode retains anonymous/rating-only empty fields; labels are never authenticated identities. The codec accepts Java's up-to-256-entry replies, skips malformed entries, publishes newest-first, normalizes CR/LF/TAB, caps wire frames at Java's 16482-byte extension limit, dedupes a normalized owner/text key regardless of rating, bounds per-pseudonym and anonymous visible entries, evicts old foreign entries at capacity, and supports local unhide. The continuation adds tolerant `filter` hints, per-connection 40/min and per-torrent 80/min admitted-entry windows, revision-aware immediate refresh after a local change (10 s floor, 600 s cadence), revision bumps for hide/trim persistence, and future-timestamp clamping on state load. `TORRENT-DETAIL <tunnel> <id> [offset] [limit]` pages the retained comments with visible/hidden/local counts; TUI uses `[`/`]`, aged timestamps, bidi stripping and confirmed hide/unhide, and Android pages with age/local markers. Trusted TUI comment labels use tr() with English fallback and es/ru/zh-Hans catalog entries; Android strings are also in all four catalogs. Live terminal/device validation remains pending.
  - Pending: differential Java peer exchange, consent/renegotiation/lifecycle and crash tests, normalized-dedupe/rating parity against Java `CommentSet`, and whitespace/rating policy confirmation. Do not infer interoperability validation from codec roundtrips.
- [ ] **[SNARK-005]** Autonomous Android native client and SAF.
  - Priority P0; Status implemented by static analysis for existing native panel, bounded SAF torrent import, priorities/comments/trackers, root creation and new document/tree SAF creation/export; pending CI compilation; pending CI tests.
  - SAF hashes incrementally, preserves URI authority, builds metainfo with native CreateV1 and exposes size/privacy/trackers/cancel/progress. Instrumented JNI vectors prepared and instrumentation APK added to manual workflow.
  - Connected SAF tree payload reads/writes, persisted per-torrent grants, startup rehashing and Binder/JNI broker. Startup verification now uses the shared one-piece-per-disk-job chain instead of blocking the disk worker with a whole-tree rehash; private resume files are read and pieces are still hashed before publication. Zero-length files emit no document open. Re-selection is resolved on the next open, and cached native handles are closed when the tree generation changes. Pending: provider fixtures, device/ENOSPC/external-replacement tests, external-router mode and first configuration-write crash recovery.
- [ ] **[SNARK-006]** Operating-system capability separation.
  - Priority P0; Status implemented by static analysis for an opt-in payload storage process and Android Binder backend; pending CI compilation; pending CI tests; global invariant pending.
  - `isolatedstorage=true` connects TorrentFile IO to inherited authenticated bounded IPC, delegated root FD, read-only/writable handles, 16KiB transfers, timeout poisoning and denied external sockets. Read/write path confinement and negative tests prepared. Requested backend failures never fall back to parent IO.
  - Pending: remove parent router/DHT writes, network/session/verification workers and complete supervisor policy; Windows backend; Android Binder recovery validation and end-to-end negative capability validation. No global no-network-plus-write claim.
- [ ] **[SNARK-007]** CI, provenance and regression coverage.
  - Priority P0; Status implemented by static analysis; pending CI compilation; pending CI tests.
  - Retains magnet/engine/DHT/comments/creator/state/priorities targets; adds real storage-worker/TorrentFile regression, option/cancellation/canonical-empty bencode vectors, JNI instrumentation source and local-state/request fuzz coverage. The DHT/PEX continuation adds `test-torrents-dht-protocol`, `test-torrents-pex`, `fuzz-torrents-krpc` and `fuzz-torrents-extensions` to the manual fuzzer list and the focused torrent CTest selection. Differential Java/native fixtures remain to be authored: Tier A is an offline parser-vector corpus with a manifest/generator revision (no real identities); Tier B is a loopback I2CP/SAM exchange against a locally hosted Java 2.14.0 harness on a private router. Neither is executed and neither may be reported as public-network interoperability. Manual workflow compiles both Android APKs; all triggers remain manual.
  - Pending: actual Linux/OpenBSD/LibreSSL/Windows/Android, Java differential/live, sanitizer/fuzzer and device runs. No earlier revision result validates this local tree.
- [ ] **[SNARK-008]** Complete advanced functional inventory.
  - Priority P1; Status in implementation (static analysis where specified).
  - Selection, shared-boundary scheduling and persisted priorities exist. This increment adds selected-file completion/status, selected tracker `left`, per-file promotion from `.part`, `GetFullLeft()` diagnostics and mixed final/`.part` restart verification. Exact resume bitfields are validated and atomically replaced; explicit recheck hashes incomplete pieces. Accepted blocks refresh piece activity instead of hitting the 22 s reset, and each connection releases its own outstanding blocks on choke, keep-alive reset, reject or disconnect. TUI/Android show selected size and privacy; tracker snapshots expose tiers and private edits fail closed. The scheduler continuation adds a 60 s per-request deadline before the 95 s blanket release, real block-length accounting, idle peer-rate decay, complete+verified+not-saving per-file progress, `eTorrentErrorFilesystem` publication on a failed write (cleared by a later verified write) and bounded best-effort corrupt-peer charging (three strikes, 64-entry in-memory table, no persisted ban). TUI `Ctrl-X`/`Ctrl-D` and Android session removal use `TORRENT-REMOVE-ALL`; Android exposes single-torrent start/stop, and `TORRENT-COMMENT-UNHIDE` parses again. Remaining: full bandwidth/connection controls, complete queue/crash recovery (`SNARK-012`), full endgame scheduling, advanced ranking/settings and exact error/retry parity. Bounded magnet recovery and eight-uploader rotation already exist. Outgoing CANCEL, Fast cancellation/choke authority, exact Reject handling and atomic epoch-bearing block leases are now Implemented / static; Pending CI compilation / Pending CI tests. Strict unsolicited Fast closure and live Java exchange remain Pending. Keep essential-operation tasks open while any capability or validation remains missing.
- [ ] **[SNARK-009]** Complete SAF payload backend and lifecycle recovery.
  - Priority P0; Status implemented by static analysis for URI-backed tree download/seeding via bounded Binder/JNI and common native payload storage; pending CI compilation; pending CI tests. Grants and priorities persist; provider bytes are rehashed after restart without trusting the resume bitfield. Unsupported seek fails without staging. Implemented statically: bounded Binder generation recovery, cancellation/retirement and provider fault fixtures; exact-document deletion; brokered cancelable export with exact-size commit/abort; document-ID/size validation before every transfer; shorter existing documents are extended only in write mode and remain unverified; grant reference counting; next-open tree re-resolution with native handle teardown; async startup verification and zero-length-file fragment suppression. The continuation probes every document through the payload backend at startup (`TorrentFile::ProbePayload`), verifies only pieces fully backed by present files, leaves missing/revoked documents downloadable, and reopens a POSIX read-only final-name handle writable after invalidation. The broker arms the 15 s/30 s watchdog only after `ioLock`, so a queued operation is not fenced for a stalled sibling, and the client bind budget recovers from a transient broker crash without an app restart. Fixtures now cover a nested multi-file tree, zero-length documents, deleted/revoked documents, same-length replacement, no-seek/socket, read-only write failure and post-retire rebind. Pending: end-to-end device death/grant/provider/ENOSPC tests, SAF resume trusted by document identity, and real-provider validation.
- [ ] **[SNARK-010]** Complete multiprocess platforms and remove remaining parent authority.
  - Priority P0; Status pending. Complete Windows storage backend and Android recovery; isolate networking/session/verification; move metadata, allocation, rename/delete, DHT and router persistent IO out of network-capable processes. Add OS-negative tests and capability-supervisor teardown/restart coverage.


## Native init services and Debian packaging (2026-10-19)

Status: implemented by static analysis; pending manual CI service/package
validation. These tasks do not claim a successful build, service start or
package install.

- [ ] **[SERVICE-001]** Provide a native systemd unit with foreground `Type=exec`, restricted user, journald logging, native state/runtime directories, bounded restart and IPC-compatible hardening.
  - Priority P0; Status implemented / static; `contrib/i2pd.service` uses `Type=exec`, a 660 s stop budget, `KillMode=mixed`, `SyslogIdentifier=open-i2pd`, no alias/readiness claim, and ships sysusers/tmpfiles policy. `systemd-analyze`, start/stop/status/reload and sandbox/IPC checks pending CI.
- [ ] **[SERVICE-002]** Provide native GNU Shepherd, OpenRC, runit, s6/s6-rc and SysVinit definitions with foreground supervision and secure paths.
  - Priority P0; Status implemented / static; native definitions cover Shepherd, OpenRC, runit, s6/s6-rc and SysVinit. OpenRC derives `retry` from `stopsig`, s6 ships `down-signal=INT`/`timeout-kill=660000`, Shepherd uses a data-dir pidfile with a 700 s stop, SysV no longer unlinks an identity-checked pidfile, and OpenBSD uses foreground rc.subr supervision. The log worker and opt-in storage workers remain isolated; network/crypto/core migration is pending. Manager start/stop/failure/signal tests pending CI.
- [ ] **[SERVICE-003]** Select exactly one init system at CMake install time and install no competing service definitions by default.
  - Priority P1; Status implemented / static; `I2PD_SERVICE_MANAGER`, `I2PD_SERVICE_DIR`, `I2PD_SERVICE_CONFDIR`, `Service` component; explicit `install(PROGRAMS/FILES)` modes for runit/s6/s6-rc and systemd sysusers/tmpfiles; `tests/check-build-system.cmake`, `tests/check-services.cmake`; configure/install matrix pending CI.
- [ ] **[DEB-001]** Modernize Debian packaging for C++23, debhelper 13, native systemd/SysV/tmpfiles, split `i2pd`/`i2pd-tui`, DEP-5 metadata and autopkgtest.
  - Priority P0; Status implemented / static; `debian/`; `LICENSE.i2pd-tools`/CC-BY-SA notices, TUI desktop/assets split, dpkg-buildflags hardening, `${perl:Depends}`, private-path preservation on upgrade and native static-package version are in place. Build, `dh_missing`, lintian, autopkgtest, install/upgrade/remove/purge and systemd/SysV coexistence pending CI.
- [ ] **[DEB-002]** Keep Debian conffiles, service ownership and TUI/daemon manifests coherent with CMake components.
  - Priority P0; Status implemented / static; `Runtime`/`Tui`/`Tools`/`Documentation`/`Service` split, desktop `Exec=i2pd-tui`, no TUI service, conffile-preserving reinstall and remove/purge checks are prepared in `debian/tests/smoke` and `.github/workflows/packaging.yml`. Package lifecycle runs remain pending CI.
- [ ] **[DEB-003]** Publish a merge-ready OpenBSD port template with rc.d, PLIST, samples and LibreSSL/paths policy.
  - Priority P1; Status implemented / static; `contrib/openbsd/{i2pd.rc,i2pd.login,i2pd.conf,port/}` uses foreground `rc_bg`, `daemon_logger`, `daemon_timeout=660`, `tunnels.conf.d`, read-only certificates, `@newuser`/`@rcscript`/`@sample` and a 0750/0640 path policy. A real external ports build, `pkg_create`/`pkg_add`, rcctl and LibreSSL runtime checks remain pending.
- [ ] **[SERVICE-004]** Add manual CI validation for service contracts and Debian packages.
  - Priority P0; Status partial / static; `.github/workflows/packaging.yml` is `workflow_dispatch`-only, actions are pinned and checkout credentials are not persisted. Static service contracts now also cover OpenBSD rc.d/login and the OpenBSD port template. The Debian job runs installed-unit `systemd-analyze`, manifest/split checks, conffile-preserving reinstall, autopkgtest and remove/purge checks. Native `s6-rc-compile`, Guile/Shepherd load, OpenRC/runit/s6 starts, RPM/static bundles and package service tests remain pending.
- [ ] **[SERVICE-005]** Document enabling, stopping, restarting, status, logging, hardening and Debian package behavior for every supported manager.
  - Priority P1; Status implemented / static; `docs/service-management.md`, `docs/user-guide/run.md`, `docs/user-guide/install.md`, `docs/build-system.md`, `docs/devs/building/unix.md`; rendered documentation and link checks pending CI.
- [ ] **[SERVICE-006]** Make daemon initialisation failure visible to service managers and align native stop semantics with the graceful drain.
  - Priority P0; Status implemented / static; `daemon/i2pd.cpp` returns `EXIT_FAILURE` when `Daemon.init()` fails. systemd/OpenRC/runit/s6/Shepherd/SysV and the unselected Upstart/dinit samples use foreground supervision and documented INT/TERM stop budgets; s6 ships `down-signal`/`timeout-kill`. Native manager failure injection, `s6-rc-compile`, Shepherd load and `systemd-sysusers`/`tmpfiles` execution remain pending CI.

## Selective upstream openssl synchronization (2026-10-18/19/20)

Reviewed branch `PurpleI2P/i2pd:openssl` through
`9725b8b227293a796c069ac270fa6b5b47cf9a13` (first-pass mark
`de32c8c3f580c2c43ca09154ecfe6a20db80d19f`). The detailed commit table and
omissions are in `docs/upstream-sync.md`.

- [ ] **[UPSTREAM-001]** Import the compatible 18/19 October router-source corrections without reverting fork architecture.
  - Priority P0; Status implemented / static; SSU2 PathChallenge state guard, I2PTunnel `view()` and header compaction, NetDb 0.9.57 floor, torrent stopped/removed persistence guards; pending CI compilation and tests. Upstream 3.0.0 release metadata and browser console changes intentionally omitted.
- [ ] **[UPSTREAM-002]** Validate Debian 12 NetDb peer-floor compatibility and the retained high-bandwidth floor.
  - Priority P0; Status implemented / static; `libi2pd/NetDb.hpp`, `test-netdb-store-lookup-hardening`; live Debian 12 peer and NetDb selection tests pending CI. The 0.9.57 floor is a peer-policy relaxation, not a parser or cryptographic weakening.
- [ ] **[UPSTREAM-003]** Add a stable I2PTunnel HTTP header parser test seam.
  - Priority P1; Status implemented by static analysis; `I2PTunnelHTTP.h` owns independent bounded incremental request/response state and stable transformed output. The production connections use the same parser as `test-i2ptunnel-http`; fragmented Connection/Upgrade, binary body, interleaved directions and byte/header bounds have prepared regressions. Pending CI compilation and pending CI tests; no socket or live HTTP validation is claimed.
- [ ] **[UPSTREAM-004]** Close the remaining torrent removal/persistence race.
  - Priority P1; Status implemented by static analysis; irreversible instance tombstones revoke new writes, and a hash reservation blocks replacement until serialized disk cleanup succeeds. Both native and isolated removal delete `.openi2pd-state` even when payload is retained; cleanup failure keeps the hash blocked until daemon restart. In-flight disk operations may finish before cleanup, never after replacement is admitted. Final shutdown snapshots retain narrowly scoped authority after membership clearing; removed instances never do.
  - Validation: prepared `test-torrents-security` regressions for direct/delegated resume revocation, queued removal/re-add, retained payload, metadata failure and POSIX no-follow removal. Pending CI compilation and pending CI tests, ASan+UBSan/TSan, storage-worker and real shutdown/crash tests. Windows path-check/delete TOCTOU and global process separation remain open.
  - Pending implementation: a dedicated regression for final shutdown snapshots after membership clearing; the source correction exists but is not covered by the deterministic removal harness.
- [ ] **[UPSTREAM-005]** Apply the applicable 2026-10-19/20 `openssl` continuation without reverting the fork architecture.
  - Priority P0/P1; Status implemented / static; `37090fe0` Intel AMT ports 16992-16995 are in `IsPortInReservedRange` with `test-routercontext-port-range`; `21ad7d43` reseed wording is adapted while retaining fail-closed `reseed.verify=true`; `db761a54`/`2598a94e`/`86dd211a` RPM Fedora Boost guards are adapted; `452da43b`/`54068be9`/`472ef88b` remain already implemented/stronger. `38cf542b`, `f8a12d9d`, `357fcc14`, `a8915cd1`, `e34db4f7`, `233e5111` and `de32c8c3` are recorded as not applicable, merge-only or obsolete in `docs/upstream-sync.md`; the RHEL 9 torrent branch is omitted pending a validated GCC 13 toolset path.
  - Files: `libi2pd/util.cpp`, `tests/test-routercontext-port-range.cpp`, `tests/CMakeLists.txt`, `contrib/rpm/i2pd.spec`, `contrib/rpm/i2pd-git.spec`, `contrib/i2pd.conf`, `contrib/openbsd/i2pd.conf`, `docs/upstream-sync.md`, `docs/files-changed.md`, `docs/dependencies.md`, `docs/build-system.md`, `docs/devs/building/unix.md`, `docs/user-guide/configuration.md`, `tests/check-build-system.cmake`, `.agents/skills/openi2pd-upstream/references/sync-checklist.md`.
  - Validation: static source/diff inspection only; `build-system-static`, `test-routercontext-port-range`, Linux/OpenBSD/Windows compilation, CTest, package/RPM checks and manual CI remain pending. No local build or test was run.

- [ ] **[UPSTREAM-006]** Apply the post-`de32c8c3` 2026-10-20 continuation without reverting the fork architecture.
  - Priority P1; Status implemented by static analysis; pending CI compilation and pending CI tests. `35e25db2` proxy error pages now use typed 400/431/500/502/504 statuses while preserving the fork's 1 MiB header bound and nil-socket guard; status constants moved to `HTTPProxy.h` and the mapping is pinned. `9725b8b2` DHT rendezvous self-announce was adapted with `DHTTorrent::GetPeers()`/`RemovePeer()`, a reserved local peer slot, `Unannounce()` on stop/remove, upstream empty-bucket fallback, `IsRemoved` suppression, `MAX_DHT_TORRENTS`, peer caps, private/stopped suppression and the fork's seed bit. `032b8a61` was already superseded by `I2PTunnelHTTP.h`; mixed-case Proxy-Connection and obs-fold rejection regressions were added. `8710fd89` is merge-only; `137dde2f` has no applicable hunk (its `0%{?rhel} <= 9` condition is false-positive when undefined); `c5e8e10a` is incompatible because it packages the removed web console.
  - Files: `libi2pd_client/HTTPProxy.*`, `libi2pd/HTTP.cpp`, `libi2pd_client/I2PTunnelHTTP.h`, `libi2pd_client/TorrentsDHT.*`, `libi2pd_client/TorrentsTunnel.cpp`, `tests/test-http-res.cpp`, `tests/test-http-proxy-limits.cpp`, `tests/test-torrents-dht-interop.cpp`, `tests/test-torrents-security.cpp`, `tests/test-i2ptunnel-http.cpp`, `docs/upstream-sync.md`, `docs/files-changed.md`, `docs/torrent/`, `ROADMAP.md`, `PROGRESS.md`, `AGENTS.md`.
  - Validation: `test-http-res`, `test-torrents-dht-interop`, `test-i2ptunnel-http` and `build-system-static` are prepared; Linux/OpenBSD/Windows/Android compilation, CTest, sanitizers/fuzzers, RPM/package and live proxy/DHT/peer checks remain pending. No local build, test, workflow, commit or push was performed.


- [ ] **[UPSTREAM-007]** Verify the post-9725b8b2 window and close residual integration gaps.
  - Priority P1; Status verified/implemented by static analysis; pending CI compilation and pending CI tests. A fresh `git ls-remote` on 2026-10-21 confirmed `9725b8b2` was the `openssl` tip at that time; the later `5bcf6101` window is covered by UPSTREAM-008. The review closed `35e25db2`/`9725b8b2` fork-side gaps: DHT self-unannounce, reserved local peer slot, `IsRemoved` guard, empty-bucket predicate, proxy status mapping constants/tests and obs-fold rejection.
  - Files: `docs/upstream-sync.md`, `libi2pd_client/HTTPProxy.*`, `libi2pd_client/I2PTunnelHTTP.h`, `libi2pd_client/TorrentsDHT.*`, `libi2pd_client/TorrentsTunnel.cpp`, tests above.
  - Validation: static comparison and prepared regressions only; no compiler, CTest, sanitizer, fuzzer, live proxy/DHT/peer or workflow run exists.

- [ ] **[UPSTREAM-008]** Apply the `9725b8b2..5bcf6101` openssl continuation (15 commits).
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Integrated torrent fixes: optional datagram-tracker port 6969 at the use site, filesystem error state published atomically from the disk worker, BEP 3 cancel handling with the fork's BEP 6 reject guard, not-interested state on completion and when the peer still has wanted pieces, duplicate/block-applied gating before hash/save/accounting, piece send through `SendBuffer` with one synchronous copy, close files on stop before resume persistence, and rate resets. Fork hardening beyond upstream: the add-time disk job and its announce continuation hold `weak_from_this().lock()` instead of raw `this`, all announce paths (initial, periodic, start, reannounce) skip a torrent with a non-zero error, and a verified piece write clears `eTorrentErrorFilesystem`. Already-equivalent: `b31431ba` DSA NULL-signature guard and `5bcf6101` piece invalidation. Omitted: `14261bb7` (GNU make), `b1a30e99` (removed Debian quilt patch), merge-only commits. No web console or legacy build files were restored.
  - Files: `libi2pd_client/Torrents.*`, `libi2pd_client/TorrentsTunnel.*`, `tests/test-torrents-priorities.cpp`, `tests/check-control-security.cmake`, `docs/upstream-sync.md`, `ROADMAP.md`, `PROGRESS.md`, `AGENTS.md`, torrent/upstream skills.
  - Residual: Java type-8/blinding/NTCP2 vectors, torrent peer runtime, OpenBSD/Windows/Android compilation and sanitizers remain pending. `Signer::Sign` fallibility and `SignVerified` were completed later (CRY-236, source-corrected). No local build, test, workflow, commit or push.
- [ ] **[UPSTREAM-009]** Review the `5bcf6101..ba38945e` openssl continuation (40 commits).
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Applied `274e1518` (SSU2 pool/service destruction order), `36c060fb` (same-origin Referer reduced to path/query), and `bbfd3485` (clear borrowed ratchet pointer before retaining reordered packets). Torrent IO, DHT parsing, RNG, stopped-torrent and I2CP behavior are already integrated or superseded by stricter local ownership/state checks. Haiku, legacy Makefiles, browser UI and optional Boost map/bitset optimizations are incompatible or not applicable. The exact 40 SHA decisions and merge-parent handling are in `docs/upstream-sync.md`.
  - Files: `libi2pd/SSU2.h`, `libi2pd/Streaming.cpp`, `libi2pd/Streaming.h`, `libi2pd_client/HTTPProxy.cpp`, upstream/torrent/memory-security Skills and synchronization reports. Regression for the private stream reorder queue remains to be designed without exposing a public test seam.
  - Validation: source/diff and static knowledge checks only; no build, tests or CI run validates this local revision.
- [ ] SNARK-010: validate OpenBSD pre-pledge supervised storage startup and explicit
  worker replacement. Socket-only handoff and inherited root are implemented
  statically; preserve runtime pledge and validate limits against admission.

## Native payload continuation (2026-10-20)

- [ ] SNARK-006/SNARK-009: common C++ payload capabilities, Android Binder piece
  IO and durable-publication guard implemented by static analysis; pending CI
  compilation and tests. Linux isolated allocation now runs in storage worker.
- [ ] SNARK-010: OpenBSD supervisor bootstrap is implemented by static analysis; pending CI compilation and tests. Respect the
  pledge prohibition on passing directory FDs; inherit authorized root at exec
  and transfer only socket channels after pledge. Keep global network/core/
  router/DHT persistence separation and Windows backend pending.

## Binder recovery and persistent-authority continuation (2026-10-20)

- [ ] SNARK-009: implemented by static analysis: stable local capabilities,
  immutable URI authority, generation/death fencing, bounded rebind/backoff,
  out-of-band cancellation and watchdog retirement. Pending CI compilation,
  CI tests and actual persisted-grant broker-death/remapping instrumentation.
- [ ] SNARK-006/SNARK-010: implemented by static analysis: isolated native
  payload promotion/removal and bounded atomic metainfo/resume/settings writes.
  Lifecycle regression registered, pending CI compilation/tests. Eight exclusive
  staging slots bound crash remnants; exhaustion requires explicit cleanup.
- [ ] SNARK-010: global privilege separation remains in implementation. Router
  keys/config/netDb/DHT persistence still runs in the network-capable parent;
  network/router/verifier worker integration and platform enforcement are not
  implemented by these torrent storage operations. Do not mark global invariant
  complete or validated.

## Persistent authority completion increment

- [ ] SNARK-009: exact SAF document deletion, brokered cancelable metainfo
  export and storage status UI implemented by static analysis; pending CI
  compilation/tests and real provider/device execution.
- [ ] SNARK-006/SNARK-010: DHT load/save delegated in isolated tunnels, with
  preserved54-byte records, bounded metadata reads and explicit legacy-name
  authority. Fixed router state worker connected before core initialization
  through privsep.routerstorage. Implemented by static analysis; pending CI
  compilation/tests. Unsupported requested backends fail closed.
- [ ] SNARK-010: global separation remains in implementation: netDb/profile/
  config/client writes, actual network/router/verifier processes and complete
  Windows/Android authority backends are still missing. These tasks cannot be
  relabelled as only pending tests. Remaining bandwidth/queue/per-file native
  promotion and protocol interoperability tasks above remain open.

## Comprehensive Java functional-parity audit (2026-10-20)

Status: recognition and scoped implementation are static only. That pass used
`i2p-2.13.0` at `9134f808337b401e8e53c73734c81fab04280c9d`. The current
target is 2.14.0; re-auditing these findings is pending under NET-026. Full inventory:
`.agents/audits/feature-parity/FEATURE-PARITY.md`; wire findings: `.agents/audits/interoperability/INTEROPERABILITY.md`.

- [ ] **[PARITY-001]** Complete the functional inventory for router, crypto,
  services, I2PSnark, administration/TUI, Android and security.
  - Priority P0; Status implemented by static analysis; reference and status
    categories recorded. No Java source was vendored or executed.
  - Files: `.agents/audits/feature-parity/FEATURE-PARITY.md`, `.agents/audits/interoperability/INTEROPERABILITY.md`.
  - Validation: documentation/link and source inspection only.
- [ ] **[PARITY-002]** Implement SSU2 migration, ML-KEM provider probing,
  RSA/SU3 verification and reseed default hardening.
  - Priority P0; Status implemented by static analysis; pending CI compilation
    and pending CI tests.
  - Files: `SSU2Session.*`, `PostQuantum.*`, `Signature.*`, `Identity.cpp`,
    `Reseed.cpp`, `Config.cpp`; focused tests registered.
  - Validation: dynamic loss/provider/RSA/SU3 vectors pending.
- [ ] **[PARITY-003]** Implement SAM pipelining/control grammar, I2CP identity-hash
  routing keys and case-preserving address-book normalization.
  - Priority P0/P1; Status implemented by static analysis; pending CI
    compilation and pending CI tests.
  - Files: `libi2pd_client/SAM.*`, `I2CP.*`, `AddressBook.*`; new tests.
  - Validation: split-frame/pipelined SAM, live I2CP and naming tests pending.
- [ ] **[PARITY-004]** Implement torrent resume/final-name verification, tracker
  parsing/limits, private-swarm announce selection, PEX and connection caps.
  - Priority P0; Status implemented by static analysis; pending CI compilation
    and pending CI tests. No live Java tracker/trackerless exchange or crash
    recovery exists.
  - Files: `Torrents.*`, `TorrentsTunnel.*`, `TorrentsControl.h`; prepared
    parity regression.
- [ ] **[PARITY-005]** Add a typed daemon-owned TUI administrative command queue
  for reseed, shutdown/cancel, tunnel reload, bandwidth, share, transit and log
  level.
  - Priority P0; Status implemented by static analysis; pending CI compilation
    and pending CI tests. No generic config writer was added.
  - Files: `TuiProtocol.h`, `daemon/TuiServerCommon.*`, `daemon/Daemon.*`,
    `tui/main.cpp`; protocol/IPC regressions prepared.
- [ ] **[PARITY-006]** Add Android reseed and runtime log-level parity without
  main-thread JNI, retaining Material 3/Java and the existing service lifecycle.
  - Priority P1; Status implemented by static analysis; pending CI compilation,
  JNI and device tests. Confirmed Reseed action, service-worker JNI, closed
  runtime log-level set, live apply after persistence and a static
  instrumentation consistency test are prepared.
- [ ] **[PARITY-007]** Close remaining functional gaps in native client/server
  tunnel creation/editing, selected-file torrent promotion, durable queue/
  bandwidth scheduling, secret-blinded I2CP and Android SAF recovery.
  - Priority P1; Status pending. These are implementation tasks, not merely
  validation tasks. Address-book administration and force recheck moved to
  PARITY-009/PARITY-010.
- [ ] **[PARITY-009]** Replace the Java address-book web editor with native TUI
  and Android list/add/replace/remove operations.
  - Priority P1; Status implemented by static analysis; pending CI compilation
    and pending CI tests. `AddressBook` exposes bounded list/add/replace/remove,
    Java-compatible name validation, shared-identity reference safety and an
    empty-index removal path. TUI Destinations and an Android Material screen
    use bounded local IPC/app-internal JNI with full base64 identities only.
    Deleted-host tombstones moved to PARITY-012. Subscription source
    list/add/remove is now implemented through typed TUI and Android controls
    (tracked in PARITY-018); live Java lookup remains open.
  - Files: `libi2pd_client/AddressBook.*`, `libi2pd/TuiProtocol.h`,
    `daemon/TuiServerCommon.*`, `daemon/Daemon.cpp`, `tui/main.cpp`,
    Android address-book/JNI bridge, `tests/test-addressbook-admin.cpp`.
  - Validation: offline name/mutation/reference tests prepared; Android
    device/instrumentation and live lookup pending.
- [ ] **[PARITY-010]** Expose I2PSnark force recheck through TUI and Android.
  - Priority P1; Status implemented by static analysis; pending CI compilation
    and pending CI tests. `TORRENT-RECHECK` is parser/dispatch-validated,
    requires a paused complete torrent, and remains on the torrent service
    thread. TUI `V` and an Android menu action use the same bounded path.
  - Files: `libi2pd/TuiProtocol.h`, `daemon/TuiServerCommon.cpp`,
    `libi2pd_client/TorrentsTunnel.cpp`, `TorrentsControl.h`, `tui/main.cpp`,
    Android `TorrentsFragment`/`TorrentControl`, tests.
  - Validation: protocol and Android command regression prepared; Android
    rejects torrent id 0 (the engine's not-found sentinel), and the engine
    storage-failure fault injection remains a follow-up.
- [ ] **[PARITY-011]** Match Java's exploratory-tunnel DatabaseStore reply-token
  policy.
  - Priority P1; Status implemented by static analysis; pending CI compilation
    and pending CI tests. A token-bearing DatabaseStore received through the
    router's tunnel is dropped before DeliveryStatus construction; direct
    stores, zero-token stores and the `0xFFFFFFFF` no-reply marker remain valid.
  - Files: `libi2pd/NetDb.hpp`, `NetDb.cpp`, `tests/test-tunnel-dsm-policy.cpp`.
  - Validation: pure policy regression prepared; live tunnel injection requires
    manual peer/CI testing.

- [ ] **[PARITY-012]** Add deleted-host tombstones and native block/unblock.
  - Priority P1; Status implemented by static analysis; pending CI compilation
    and pending CI tests. `deleted.txt` is loaded with a 64 KiB/256-pattern
    bound; names are normalized and matched by an anchored bounded glob.
    Removing a name persists an exact tombstone, subscription merges skip a
    matching name, and an explicit add clears matching patterns. TUI
    `ADDRESS-BLOCK`/`ADDRESS-UNBLOCK` plus Destinations keys `b`/`u`; Android
    Address book exposes block, unblock and a blocked-name list. The storage
    mutation is atomic tmp+rename and does not delete key material.
  - Files: `libi2pd_client/AddressBook.*`, `libi2pd/TuiProtocol.h`,
    `daemon/TuiServerCommon.*`, `daemon/Daemon.cpp`, `tui/main.cpp`,
    Android address-book/JNI bridge, `tests/test-addressbook-admin.cpp`,
    `tests/test-tui-protocol.cpp`.
  - Validation: offline matching, persistence, merge-skip, add-clears-block and
    protocol tests prepared; CI/device runs pending.
- [ ] **[PARITY-013]** Preserve and edit I2PSnark metainfo; add Android
  remove-with-data.
  - Priority P1; Status implemented by static analysis; pending CI compilation
    and pending CI tests. `Torrent` retains bounded raw top-level keys other
    than announce/announce-list/info, so tracker and metadata rewrites keep
    comment, created-by, creation date, url-list, encoding and extension data.
    Comment and created-by editing require a paused torrent, validate UTF-8 and
    bounds, and persist through the existing atomic/no-follow torrent writer.
    TUI detail keys `e`/`E`; Android metadata dialog and a separate destructive
    remove-with-data action use the bounded control protocol.
  - Files: `libi2pd_client/Torrents.*`, `TorrentsTunnel.cpp`,
    `TorrentsControl.h`, `libi2pd/TuiProtocol.h`, `daemon/TuiServerCommon.cpp`,
    `tui/main.cpp`, Android `TorrentsFragment`/`TorrentControl`, tests.
  - Validation: metainfo-preservation/round-trip, TUI parser and Android builder
    regressions prepared; CI/device runs pending.
- [ ] **[PARITY-016]** Router security: startup operator blocklist and lookup admission.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. New `libi2pd/Blocklist.{h,cpp}` parses the Java-compatible `blocklist.txt` (IPv4 address/range/CIDR 3..32, IPv6 literal with `;`, 44-char base64 router hash, `#` comments, optional `reason:` prefix) with hard line/file/entry caps, builds sorted/merged IPv4 ranges plus exact IPv6/hash sets, and publishes one immutable snapshot atomically before `NetDb::Start()` loads cached RouterInfos. Explicit `ADMIN BLOCKLIST-RELOAD` validates a complete nonempty replacement and swaps the snapshot atomically, preserving the previous snapshot on rejection and revoking reload at Stop; there is no automatic file watcher. Hostnames are skipped (no DNS), IPv6 ranges and GeoIP/country blocking are not implemented. Enforcement: SSU2/NTCP2 inbound admission, outbound peer creation, netDb store and router/floodfill selection, and `IsRouterBanned`. Runtime router bans are in-memory only (1024 entries, cleared on restart). NetDb lookup budget is now floodfill 14 / non-floodfill 3 per 120 s reply tunnel, and a non-floodfill drops both EXPL and ANY before the throttle is charged.
  - Files: `libi2pd/Blocklist.{h,cpp}`, `libi2pd/NetDb.{cpp,hpp}`, `libi2pd/Profiling.{cpp,h}`, `libi2pd/Transports.{cpp,h}`, `libi2pd/SSU2.cpp`, `libi2pd/SSU2OutOfSession.cpp`, `libi2pd/NTCP2.cpp`, `libi2pd/Config.cpp`, `build/CMakeLists.txt`, `daemon/UnixDaemon.cpp`, `contrib/i2pd.conf`, `tests/test-blocklist-{parse,enforce}.cpp`, `tests/test-netdb-stop-admission.cpp`.
  - Residual: go-away RouterInfo replies, floodfill store-count admission, stale-RouterInfo selection refresh and `router.floodfillParticipant` remain (`PARITY-020`); no live floodfill/peer run and no compiler/CTest run exists.
- [ ] **[PARITY-018]** Provide subscription-source and router-ban administration through TUI and Android.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Bounded TUI reads `ADDRESSBOOK-SUBSCRIPTIONS [limit]` and `BLOCKLIST [limit]` plus typed daemon-queue writes `ADDRESS-SUB-ADD/REMOVE <http(s)-url>` and `NETDB-BAN/UNBAN <base64-hash>` remain closed operations. TUI Destinations keys `s`/`x` edit subscriptions and NetDb keys `b`/`u` ban/unban; Android AddressBook and RuntimeAdmin screens use bounded service-worker calls and dedicated JNI methods. Subscription validation is repeated by native code and `subscriptions.txt` is rewritten atomically; runtime bans never rewrite the blocklist file. Android exposes typed subscription and ban operations, but not the full blocklist record view/counters.
  - Files: `libi2pd/TuiProtocol.h`, `daemon/TuiServerCommon.{h,cpp}`, `daemon/Daemon.cpp`, `tui/main.cpp`, `android/app/src/main/java/dev/uhden/i2pd/router/{AddressBookFragment,RuntimeAdminFragment,RouterService,DaemonWrapper,I2PD_JNI}.java`, `android/app/src/main/cpp/i2pd_android.cpp`, tests and `docs/tui-ipc.md`.
  - Validation: native parser/security and Android `RuntimeAdminPolicyTest` regressions are prepared; no IPC, TUI, Gradle, Android device or CI run exists.
- [ ] **[PARITY-022]** Apply live transit, bandwidth and share controls on Android.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Android Runtime admin now uses dedicated service-worker/JNI operations for live transit, bandwidth and share. Java and native layers validate closed bandwidth tokens and the share range; stopped-router calls are rejected. Commands use the existing typed daemon queue and do not write restart-only preferences or configuration.
  - Files: `android/app/src/main/cpp/i2pd_android.cpp`; Android `RuntimeAdminFragment`, `RouterService`, `DaemonWrapper`, `I2PD_JNI`, `RouterRepository`, `RouterViewModel`, `RuntimeAdminPolicy`, localized resources and focused instrumentation/policy tests.
  - Validation: compile-free XML, locale and JNI-symbol checks were reported passing by the Android audit agent. Manual Gradle/Android CI compilation and tests, device behavior, callback lifecycle, and main-thread enforcement remain pending; none was run locally.
- [ ] **[SNARK-012]** Durable magnet/session queue recovery and advanced peer policy.
  - Priority P1; Status Partially implemented / static; Pending CI compilation; Pending CI tests. CONT-017 adds bounded v1 unresolved records, startup recovery before announce, duplicate hint merging and pause fallback until metainfo plus administrative state are durable. Policy scan precedes resolved recovery; incomplete scans withhold resolved admission. CONT-040 supplies bounded eight-slot rotation; advanced ranking/exact timing remain open. See `docs/torrent/local-state.md`. Still open: BEP 12 ordered tiers, endgame with CANCEL send, per-torrent/session bandwidth limits, per-file or per-piece recheck, and typed torrent result codes/truncation flags in the IPC snapshot.
  - Pinned Java evidence: `SnarkManager.saveMagnetStatus()` persists infohash, trackers, display name and running state; `PeerCoordinator` caps uploaders and rotates unchokes; `BandwidthManager` applies global/torrent/peer queues. Peer-rate observation is not equivalent to admission or shaping.
  - Files: `TorrentsTunnel.*`, `TorrentsState.*`, `Torrents.*`, `TorrentsControl.*`, `TuiProtocol.h`, Android `TorrentControl`/`TorrentsFragment`.
  - Residual: no compiler/CTest/device/live peer run exists.

- [ ] **[SNARK-011]** Tracker announce parity and scheduling.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. HTTP and BEP 15 announces now send whole-torrent `left` (phony 1 without metadata) and `event=completed` only after every piece is verified, while local Seeding/promotion stay selection-based. A tracker-advertised `interval` is floored at 15 minutes and raised to a larger `min interval`; failures use a short internal retry ladder capped at 30 minutes and a success resets it. Constants `MIN_TRACKER_ANNOUNCE_INTERVAL`/`MAX_TRACKER_FAILURE_BACKOFF`, `TrackerSchedule` and `Torrent::GetAnnounceProgress()`.
  - Files: `libi2pd_client/Torrents.{h,cpp}`, `libi2pd_client/TorrentsTunnel.cpp`, `tests/test-torrents-tracker-schedule.cpp`, `tests/test-torrents-priorities.cpp`, `tests/test-torrents-verify-parity.cpp`.
  - Residual: session up/down rate limits, uploader slots/rotation, durable magnets, persisted/blame-based peer bans and CANCEL sending remain open; no live tracker/peer or CI run exists.
- [x] **[PARITY-019]** Client-service parity: server-tunnel filters, proxy Digest, per-tunnel control.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. The 2026-10-26 continuation added the bounded `filterDefinition` parser/evaluator (`default`, `explicit`, `file`, `record`, first match wins, mtime-cached file, 4096-entry counters), a pre-accept admission predicate on `StreamingDestination` with `limitAction=drop|reset`, `targetForPort.<port>` (443/22 reset without a mapping), `spoofedHost.<port>`, `rejectInproxy`/`rejectReferer`/`rejectUserAgents`, POST throttling (429), `enable`/`startOnLoad`, stable `name=`, per-tunnel `GetTunnelServices`/`StartTunnel`/`StopTunnel`, virtual handler teardown (stopped tunnels now close live connections), default-acceptor isolation and RFC 7616 Basic/Digest proxy authentication (MD5/SHA-256, nonce cache, failure delay). The HTTP proxy also rejects non-http(s) schemes, sanitizes proxied responses, escapes generated pages and never echoes an outproxy URL.
  - Files: `libi2pd_client/I2PTunnelAccessFilter.*`, `I2PTunnel.*`, `I2PService.*`, `ClientContext.*`, `HTTPProxy.*`, `SOCKS.*`, `libi2pd/Streaming.*`, `libi2pd/Config.cpp`, tests `test-i2ptunnel-{stop,filter,targets}`, `test-streaming-limitaction`, `test-socks-resolve`, `test-http-proxy-limits`, `test-proxy-auth`.
  - Residual: Java `i2ptunnel.config` import/export and full option mapping, per-tunnel Digest/outproxy/auth-hash compatibility, `proxy.i2p` `/add`/`/b32`/theme pages, SOCKS per-port outproxies, IRC DCC opt-in, `delayOpen`, and arbitrary config writers stay open; Java type aliases (`httpclient`, `httpserver`, `sockstunnel`, `socksirctunnel`, `ircserver`), per-section auth isolation, `ipmapping.<ip>=<domain>`, asynchronous SOCKS upstream handoff and acceptor ownership are implemented statically; no live proxy/tunnel/Java peer run exists.
- [ ] **[PARITY-021]** Application-service administration through typed TUI/Android verbs.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Adds `ADMIN TUNNEL-START/TUNNEL-STOP <name>` (outcome `started|stopped|already-running|already-stopped|unknown`, post-action `running`), `ADMIN ADDRESS-REPLACE` (plain `ADDRESS-ADD` now answers `exists` instead of re-pointing a curated name), a non-blocking `ADMIN RESEED` (`started|already-running|disabled`) with `netdb.reseed.*` phase/error/timestamps, `tunnel.service` rows in `SERVICES`, TUI services/netdb/destinations actions and Android JNI/screens for tunnel control, reseed status, add-vs-replace, subscriptions and NetDb ban/unban. All writes remain a closed typed set; no generic config writer and no web console.
  - Files: `libi2pd/TuiProtocol.h`, `daemon/{TuiServerCommon.*,Daemon.cpp}`, `tui/main.cpp`, `android/app/src/main/**`, `tests/test-tui-protocol.cpp`.
  - Residual: no per-tunnel restart/enable-disable or external INI editor (managed profiles v1-v4 cover bounded create/edit/retire), no reseed cancel verb; newer TUI strings still need es/ru/zh-Hans catalog entries (`I18N-004`); no Gradle/device run exists.
- [ ] **[RS-107]** Cancellable reseed lifecycle and status.
  - Priority P0/P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Reseed no longer deletes cached RouterInfos when a downloaded bundle is stale (stale entries are skipped and counted), runs as an owned `std::jthread` with stop-token cancellation and per-phase/per-host I/O deadlines, and exposes `RequestReseed()` (non-blocking, single-flight) plus a bounded `ReseedState` (phase/enabled/attempts/last error/timestamps). `reseed.disable`/`i2p.noReseed` are honoured; proxy credentials are redacted from every log and from the status; `netid` URL composition matches a real query parameter.
  - Files: `libi2pd/Reseed.{h,cpp}`, `libi2pd/NetDb.{hpp,cpp}`, `libi2pd/Config.cpp`, `daemon/{Daemon.cpp,I2PControl.cpp}`, tests `test-reseed-{outdated-bundle,lifecycle,redaction,netid-url}`.
  - Residual: daemon bootstrap still waits synchronously for the first reseed; no `Date`-header clock recovery or non-SU3 directory fallback; no live reseed server run.
- [ ] **[RS-108]** Decide safe manual reseed URL and bundle import parity.
  - Priority P2; Status Pending. Java 2.14 console accepts a user URL or uploaded ZIP/SU3 and has proxy/URL controls. Native admin intentionally offers only configured-source, single-flight reseed; arbitrary URL/path input is not allowed. Before adding SAF import, specify trust rules for unsigned ZIP RouterInfos, provider authority, bounds, authentication, cancellation and status; before URL support, specify I2P-only resolution and proxy credential handling.
  - Reference: Java `ConfigReseedHandler.java` and `Reseeder.java`, SU3 spec; see `.agents/audits/feature-parity/FEATURE-PARITY.md` §18.
  - Validation: trust-model and signed/unsigned bundle vectors required; no implementation or CI validation exists.
- [ ] **[AB-106]** Address-book persistence, feed retraction and validation parity.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. All address-book artifacts (index, hosts dump, identities, etags, deleted.txt, entry-source sidecar) use the atomic no-follow writer; `AddAddressChecked` distinguishes `Exists` from replace and `ADMIN ADDRESS-ADD` no longer re-points; `hosts.txt` `#!action=delete` retracts only names whose recorded origin matches the fetching subscription; destination length (516–616) and host-label rules match Java; HTTP 304 keeps the ETag and cadence; a bounded 32-entry/60 s negative cache avoids repeat lookups (b33 never cached).
  - Files: `libi2pd_client/AddressBook.{h,cpp}`, `daemon/{TuiServerCommon.*,Daemon.cpp}`, `android/app/src/main/**`, tests `test-addressbook-{actions,cache,persistence}`.
  - Residual: feed retraction relies on the `entry-sources.txt` sidecar (deleting it only disables retraction); signed entries verify canonical `sig`/`oldsig` and enter the explicit local review queue (`AB-107`); all artifacts are now mode 0600; signed-feed Java vectors and no live subscription/resolver run remain pending.
- [ ] **[AB-107]** Implement I2P Proposal 112 signed address-book feed actions.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Java verifies canonical `sig` and, for destination-changing commands, `oldsig` before applying actions. Local parsing now verifies trimmed/lower-case `name=dest` canonical preimages with sorted properties and `sig`/`oldsig`, and stages signed actions in the explicit local review queue instead of applying them automatically; origin matching alone is not authenticity. Preserve source ownership, tombstones and explicit operator review.
  - Files: `libi2pd_client/AddressBook.cpp`, address-book tests and `.agents/audits/interoperability/INTEROPERABILITY.md`; coordinate `openi2pd-cryptography` and `openi2pd-i2p-interop` review.
  - Validation: signed/invalid, old-destination authority, canonicalization, cross-feed origin and migration regressions are prepared in `test-addressbook-actions`/`test-addressbook-persistence`; signed Proposal 112/Java corpus and manual CI execution remain pending.
- [ ] **[SEC-029]** Auxiliary service hardening (BOB, I2PControl, NTP, UPnP).
  - Priority P0/P1; Status Implemented / static; Pending CI compilation; Pending CI tests. BOB is loopback/same-UID only, caps sessions at 16, bounds command lines at 4 KiB, parses ports with `from_chars` and gates `getkeys` behind `bob.allowgetkeys`; its handlers log no operands. The I2PControl AF_UNIX path is validated by type/owner before replacement, restricted to 0600, removed only while it is still the socket this process created, and requires a same-UID peer where credentials exist; JSON ids/strings are escaped, `API` is validated and the Java error objects are emitted; bandwidth values are strictly parsed and independent. NTP replies are validated (source, mode, leap, stratum, root delay/dispersion, origin) and a large offset needs three agreeing servers. UPnP uses a 3-hour renewable lease, replaces superseded mappings and refuses a same-host IGD.
  - Files: `libi2pd_client/BOB.cpp`, `daemon/I2PControl.{h,cpp}`, `daemon/I2PControlHandlers.{h,cpp}`, `daemon/UPnP.{h,cpp}`, `libi2pd/Timestamp.{h,cpp}`, `libi2pd/Config.cpp`, tests `test-i2pcontrol-{json,socket}`, `test-bob-command`, `test-upnp-mapping`, `test-ntp-timesync-lifecycle`.
  - Residual: BOB is a TCP listener so a per-UID check is only available where the kernel reports INET peer credentials; Windows has no local-socket peer credentials (a non-default password is required); UPnP status is not yet wired to the TUI/Android; no live IGD/NTP/BOB client run.
- [x] **[I18N-004]** Translate the native TUI, prompts, status and BitTorrent panels.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. The three translated catalogs carry 628 keys with identical key sets, plus English identity fallback: status/NetDb/config/destinations/services/logs panels, table headers, torrent table and five detail tabs, compact navigation, wrapped help/CLI prose, duration/summary templates, prompts, known status/errors, HTTP proxy pages and autoconf_i2pd. Unknown daemon bodies and user data remain untouched.
  - Files: `i18n/{Spanish,Russian,ChineseSimplified}.cpp`, `tui/main.cpp`, `libi2pd_client/HTTPProxy.cpp`, `tools/autoconf_i2pd.cpp`, `i18n/I18N.cpp`, `tests/test-i18n-locale.cpp`.
- [x] **[I18N-005]** Native catalog contract, plurals and localized confirmation tokens.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `i18n/check-i18n-catalogs.pl` (run by `i18n-static`) verifies es/ru/zh key parity, printf/placeholder and trailing-space parity, UTF-8/BOM/CRLF hygiene, plural-form arity (es 2, ru 3, zh 1), rejects translated config/protocol identifiers and requires every `tr`/`SetStatus`/`BeginPrompt` literal (including adjacent-literal concatenation) to exist in all catalogs. `SetStatus` and `BeginPrompt` translate at their boundary (a `"> "`-prefixed status was previously unreachable), `IsAffirmative` accepts `s/sí/д/да` to match the advertised `[s/N]`/`[д/Н]` hints, `TorrentStatusText` localizes wire status tokens for display only, and `BuildDetailGeneral` sizes its wrap budget from display columns. Plural tables cover nodes/buckets/torrents/ranges/addresses/records/days/threads/peers/connections/tunnels/attempts/samples/files; `test-i18n-locale` asserts real es/ru/zh values and Russian one/few/many.
  - Files: new `i18n/check-i18n-catalogs.pl`, `i18n/*.cpp`, `tui/main.cpp`, `tests/check-i18n.cmake`, `tests/test-i18n-locale.cpp`.
- [x] **[I18N-006]** Android plural, notification and error-catalog completion.
  - Priority P1; Status Implemented / static; Pending Gradle/AAPT2/device tests. Replaced `logs_summary_format`, `torrent_count` and `runtime_admin_reseed_status` strings with `<plurals>` in all four locales (ru one/few/many/other) and switched the call sites to `getQuantityString`. Hardcoded creation/validation/operation errors now come from `torrent_creation_failed_unknown`, `torrent_create_source_invalid` and `torrent_operation_failed_generic` through a typed `TorrentControl.UserMessageException`; the log row uses `log_row_description`; the notification channel has a translated name and description; the zh tracker label is no longer the English token; Russian router/reseed terminology is unified. `check-android-locales.pl` now validates plural arity/placeholders, rejects non-positional placeholders and walks app/test references; `LocaleResourceTest` asserts zh-TW/zh-Hant English fallback and Russian plural forms.
  - Files: `android/app/src/main/res/values*/strings.xml`, `RouterViewModel.java`, `TorrentControl.java`, `TorrentsFragment.java`, `LogsFragment.java`, `RuntimeAdminFragment.java`, `LogAdapter.java`, `RouterService.java`, `android/tools/check-android-locales.pl`, `LocaleResourceTest.java`.
- [ ] **[I18N-007]** Remaining native help and CLI prose.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests for TUI help, --help descriptions and local option/configuration diagnostics. Translated help wraps by display columns before calculating scroll bounds. Command spellings and machine-readable output remain unchanged; standalone-tool coverage is tracked by I18N-003.
  - Files: `tui/main.cpp`, `libi2pd/Config.cpp`, `tools/*.cpp`, `i18n/*`.
- [ ] **[PARITY-020]** NetDb propagation and floodfill-policy parity.
  - Priority P1/P2; Status Missing / partial. Deferred: go-away RouterInfo on store ack and lookup replies, non-floodfill published-LeaseSet answers, Java probabilistic store admission, stale-RouterInfo selection refresh and reseed URL-list reconciliation. Java `router.floodfillParticipant` defaults to `auto`, with a hidden-router override and a substantial runtime monitor; local `floodfill` is an explicit false-by-default boolean. Do not alias them or map `auto` to false. Reference `FloodfillMonitorJob.shouldBeFloodfill()`, `FloodfillNetworkDatabaseFacade`, `HandleFloodfillDatabaseStoreMessageJob`, `HandleDatabaseLookupMessageJob`, `KademliaNetworkDatabaseFacade`, `Reseeder.java`.
- [ ] **[SEC-028]** Stop subscription merges from re-pointing curated `.i2p` names.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. An automatic merge keeps any destination that existed before the merge (Java `Daemon.java`), counts conflicts with a bounded in-memory counter and bounded warnings, and never writes a conflict file or binary format. Duplicate lines inside one source keep last-wins; explicit add/replace/remove, tombstones, `.i2p.alt`, `www.` fallback, caps and atomic writers are unchanged. Source administration (`GetSubscriptions`/`AddSubscription`/`RemoveSubscription`, `IsValidSubscriptionURL`) is wired to typed TUI and Android controls.
  - Files: `libi2pd_client/AddressBook.{h,cpp}`, `tests/test-addressbook-merge.cpp`, `tests/test-addressbook-admin.cpp`, `libi2pd/TuiProtocol.h`, `daemon/{TuiServerCommon.*,Daemon.cpp}`, `tui/main.cpp`.
  - Residual: signed subscription entries/`#!` actions are implemented statically through the explicit review queue (`AB-107`, pending CI); a persistent conflict book remains absent and `https` subscription sources are accepted while the fetch path still uses a plain I2P stream (pre-existing); no live subscription/resolver or CI run is claimed.
- [ ] **[PARITY-014]** Close the remaining 2.14.0 functional-parity backlog
  identified by the scoped audit.
  - Priority P1; Status Partially implemented / static; Pending CI compilation;
    Pending CI tests. Implemented statically in this increment: reseed
    `?netid=` URL composition and Java's two-server/100-router-info acceptance
    threshold (`AppendReseedNetId`, `MIN_RESEED_SERVERS`,
    `MIN_RESEED_ROUTER_INFOS`; `test-reseed-zip-bounds`), plus Streaming
    per-peer/total minute/hour/day admission windows
    (`StreamingConnectionThrottle`, `test-streaming-throttle`). The 2026-10-25
    audit split the remainder into PARITY-016 (blocklist/lookup admission),
    PARITY-018 (subscription/ban administration), SEC-028 (merge precedence),
    SNARK-011 (tracker parity), PARITY-019 (filters/Digest/per-tunnel control)
    and PARITY-020 (netDb propagation). PARITY-019 is now implemented
    statically: server-tunnel `filterDefinition` with the pre-accept seam and
    drop/reset actions, HTTP Digest, `targetForPort`/`spoofedHost`/`reject*`/
    POST throttling, `startOnLoad` and per-tunnel start/stop (PARITY-021).
    Still pending: Streaming `limitAction` reset/HTTP/custom (drop/reset are
    implemented; HTTP/custom are not); peer profile detail; torrent
    uploader/bandwidth scheduling; OpenBSD port `SYSCONFDIR`; Android D8/R8
    Java 25 dexing evidence; and (at that point) disk-domain mutation in
    `TorrentsTunnel::InitTorrentFiles`, later closed statically by
    `PROP-2065` in the December 25 continuation. SAM 3.3
    `LISTEN_PROTOCOL`/dispatch, OpenBSD `WANTLIB` and `i2pd_privsep`
    capability parity are corrected statically.
  - Ordered full-equivalence workstreams and acceptance criteria are in
    `.agents/audits/feature-parity/FEATURE-PARITY.md` §12. Each one is completed as a whole; no
    partial wire action is presented as equivalence.
  - Files: `libi2pd/Reseed.{h,cpp}`, `libi2pd/StreamingThrottle.h`,
    `libi2pd/Streaming.{h,cpp}`, `libi2pd/Destination.{h,cpp}`,
    `libi2pd/Datagram.{h,cpp}`, `libi2pd/Config.cpp`,
    `libi2pd_client/{SAM,HTTPProxy,SOCKS,ClientContext}.*`,
    `tests/test-reseed-zip-bounds.cpp`, `tests/test-streaming-throttle.cpp`,
    `tests/test-sam-subsessions.cpp`, `tests/test-proxy-auth.cpp`,
    `contrib/openbsd/port/Makefile`, `tests/check-packaging.cmake`;
    matrix `.agents/audits/feature-parity/FEATURE-PARITY.md` §10 and §12.
  - Validation: source inspection and `git diff --check` only; no candidate
    was compiled or executed.
- [ ] **[PARITY-008]** Validate every changed path through manual CI and
  controlled interoperability/device runs.
  - Priority P0; Status pending CI. Required: Linux/OpenBSD/LibreSSL/Windows
  compilation, CTest, sanitizers/fuzzers, Java 2.14.0 differential harness,
  Android Gradle/JNI/Lint/device and package/service tests.
  - No local build, test, workflow run, commit or push is authorized here.

## Client hardening continuation (2026-10-21)

- [ ] **[NET-026]** Rebase the comparison and interoperability evidence on I2P Java 2.14.0.
  - Priority P0; Status in implementation. Reference configuration/docs are implemented by static analysis: tag `i2p-2.14.0`, peeled commit `3c98503c5f14efe7bdd783528ba7f621f12d8081`, tag object `9db233ed7241599eba76f29b8c334eaaf3db2e87`. Current-target and historical-fixture checks use separate external checkouts; existing 2.13.0 bytes and source citations are preserved.
  - Pending implementation: full 2.13.0-to-2.14.0 subsystem delta review, new or rechecked provenance/vectors and remaining functional corrections. A scoped 2026-10-21 read-only review covered administration, address book, client services, torrent and selected router/tunnel candidates (PARITY-009..014); it does not complete the full matrix. Reference pinning alone does not complete that work.
  - Validation: official remote refs inspected; scripts/CMake/manual workflow edits pending CI tests. No source comparison against 2.14.0, Java execution, compilation or interoperability validation has been performed for this transition.

- [ ] **[SEC-015]** Bind address-book datagram lookup replies to the requested resolver and bound outstanding authority.
  - Priority P0; Status implemented by static analysis; the production lookup registry binds nonce, normalized name, authenticated resolver identity and monotonic creation time. Pending requests are capped at 256, expire after 120 seconds and reject duplicate requests/nonce collisions. Wrong senders and ports cannot consume a legitimate request; RNG failure is fail-closed and shutdown clears the registry.
  - Files: `libi2pd_client/AddressBook.cpp`, `libi2pd_client/AddressBook.h`, `tests/test-addressbook-case.cpp`, `tests/CMakeLists.txt`, `.github/workflows/build.yml`.
  - Validation: prepared resolver-authority, replay, collision, capacity, expiry and shutdown regressions; pending CI compilation and pending CI tests on Linux/OpenBSD/Windows, ASan+UBSan/TSan and controlled datagram exchange. Slow replies beyond the deadline are deliberately rejected. Broader subscription and destination lifecycle work remains open.

- [ ] **[SEC-017]** Fix peer-controlled family-signature fail-open.
  - Priority P0; Status implemented by static analysis; pending CI compilation/tests. A known family with a malformed/non-64-byte base64 signature is now rejected instead of returning true. Unknown families retain the existing “no local policy opinion” result.
  - Files: `libi2pd/Family.cpp`; regression requires a family key-injection seam or generated certificate fixture.
  - Validation: no Java family vector or ASan run yet.
- [ ] **[SEC-018]** Bound router garlic/DeliveryStatus payload reads.
  - Priority P1; Status implemented by static analysis; pending CI compilation/tests. `PostGarlicMessage` checks the declared length against `I2NP` payload length minus the four-byte prefix, requires the minimum clove size, and `PostDeliveryStatusMessage` rejects truncated messages before reading the token.
  - Files: `libi2pd/RouterContext.cpp`.
  - Validation: prepared malformed-length regression not yet added to a runnable test.
- [ ] **[SEC-019]** Harden Garlic clove walking.
  - Priority P1; Status implemented by static analysis; pending CI compilation/tests. Encrypted/destination/tunnel/router pointers are checked against remaining bytes before advancement, I2NP message lengths must include a complete header, allocation failures are handled, and the final clove trailer is bounded before pointer movement.
  - Files: `libi2pd/Garlic.cpp`.
  - Validation: clove-boundary and ASan tests remain pending.
- [ ] **[SEC-020]** Fail NTCP2 closed when SipHash provider setup fails.
  - Priority P1; Status implemented by static analysis; pending CI compilation/tests. `SetSipKeys` is now fallible, checks every EVP operation and avoids installing partially initialized MD contexts; both handshake directions terminate instead of proceeding with invalid contexts.
  - Files: `libi2pd/NTCP2.cpp`, `NTCP2.h`.
  - Validation: provider-failure and ASan tests remain pending.
- [ ] **[SEC-021]** Bound torrent piece/index and DHT empty-vector paths.
  - Priority P1; Status implemented by static analysis; pending CI compilation/tests. Peer `have`/choke/terminate paths check the torrent piece count before `GetPiece`, and empty DHT node vectors no longer construct a `string_view` from a possibly-null pointer.
  - Files: `libi2pd_client/Torrents.cpp`, `TorrentsDHT.cpp`.
  - Validation: fuzz/ASan/TSan torrent regressions remain pending.
- [ ] **[SEC-022]** Harden Android SAF/JNI exception and lifecycle paths.
  - Priority P0/P1; Status partially implemented by static analysis; pending CI compilation/device tests. SAF root/read/remove calls now stop before further JNI calls after a Java exception; `JniScalarCall` clears a pending exception; native daemon start is idempotent/refuses a stopping daemon; the torrent recheck action catches invalid IDs.
  - Files: `android/app/src/main/cpp/i2pd_android.cpp`, `DaemonAndroid.cpp`, `android/app/src/main/java/dev/uhden/i2pd/router/TorrentsFragment.java`.
  - Validation: CheckJNI/ASan device tests, service restart and SAF fault injection remain pending.
- [ ] **[SEC-023]** Harden IPC/TUI bounds and lifetime.
  - Priority P1; Status partially implemented by static analysis; pending CI compilation/tests. Torrent-detail comments are capped, admin-result messages carry an explicit length instead of an unbounded `strlen`, and rest-of-line arguments reject control bytes.
  - Files: `daemon/TuiServerCommon.*`, `daemon/Daemon.cpp`, `libi2pd/TuiProtocol.h`, `tests/test-tui-ipc-regression.cpp`, `tests/test-tui-protocol.cpp`.
  - Validation: TUI IPC/fuzz tests remain pending.
- [ ] **[SEC-024]** Fix offline-key chaining and reseed/HTTP truncation.
  - Priority P1; Status implemented by static analysis; pending CI compilation/tests. `CreateOfflineKeys` rejects an already-offline key; file-name reads require exact `gcount`; HTTP header values reject C0/DEL controls; malformed status/header regressions are prepared.
  - Files: `libi2pd/Identity.cpp`, `Reseed.cpp`, `HTTP.cpp`, `tests/test-http-res.cpp`.
  - Validation: ASan/MSan and SU3/HTTP malformed vectors remain pending.
- [ ] **[SEC-025]** Track remaining SSU2/RouterInfo/lifetime races found by the audit.
  - Priority P1; Status Partially implemented / static; Pending CI compilation; Pending CI tests. SEC-027 closed the introducer-snapshot race, Streaming destination/Stream teardown race and `TorrentFile` handle serialization. AUDIT-DEC24-03/06 close memory-pool lifetime via shared state, SSU2 endpoint snapshots, RouterContext address-slot COW, SAM executor-affine stream state and datagram receiver lifetime. Still open: SSU2 socket sharing/receive-send ownership, ratchet crypto-context serialization and remaining live RouterInfo state; the `TorrentsTunnel::InitTorrentFiles` disk-domain mutation was later closed statically by `PROP-2065` in the December 25 continuation.
  - Files: `libi2pd/SSU2*`, `RouterInfo.*`, `RouterContext.*`, `Garlic.*`, `ECIESX25519AEADRatchetSession.*`, `Datagram.*`, `util.h`, `libi2pd_client/TorrentsTunnel.cpp`.
  - Validation: TSan/ASan and shutdown/receiver-lifetime tests remain mandatory in manual CI.
- [ ] **[CONC-001]** Make the base `RunnableService` lifecycle safe from its own handler.
  - Priority P1; Status implemented by static analysis; pending CI compilation/tests. `StopIOService` no longer self-joins; a same-thread request leaves the joinable worker for a later external join, while destruction from the handler detaches instead of terminating. Start is idempotent.
  - Files: `libi2pd/util.*`, `tests/test-runnableservice-lifecycle.cpp`.
  - Validation: prepared self-stop regression; TSan/restart stress pending.
- [ ] **[CONC-002]** Make `Transports` stop/start and shutdown state atomic and ordered.
  - Priority P1; Status implemented by static analysis; pending CI compilation/tests. Running/online/bound flags are atomic, Start is idempotent, timer cancellation happens after joining the owner thread, peer/session refs are dropped while both server contexts are alive, and `m_Peers` is cleared under its mutex.
  - Files: `libi2pd/Transports.*`.
  - Validation: stop/start and TSan stress pending.
- [ ] **[CONC-003]** Restart `I2PControl` and shared daemon shutdown flags safely.
  - Priority P1; Status implemented by static analysis; pending CI compilation/tests. `I2PControlService` restarts its `io_context`, uses an atomic running flag and cannot double-start; daemon `running`, graceful interval and transit-restore state are atomic.
  - Files: `daemon/I2PControl.*`, `daemon/Daemon.h`, `daemon/UnixDaemon.cpp`.
  - Validation: restart/TSan/shutdown-latency tests pending.
- [ ] **[CONC-004]** Remove shared crypto scratch and family-map races.
  - Priority P1; Status implemented by static analysis; pending CI compilation/tests. Tunnel build decryption now returns a caller-owned `NoiseSymmetricState`; `Families` protects its key map with a shared mutex.
  - Files: `libi2pd/RouterContext.*`, `libi2pd/TransitTunnel.cpp`, `libi2pd/Family.*`.
  - Validation: parallel build-record and family reload tests pending.
- [ ] **[CONC-005]** Address the remaining lifecycle/ownership hotspots.
  - Priority P1; Status Partially implemented / static. Per-profile state and canonical publication are addressed by CONC-009; AUDIT-DEC24-03/06 also close RouterInfo address-slot COW, SSU2 endpoint publication, TorrentsTunnel raw receiver/timer captures and datagram receiver lifetime. Still open: profile-storage cross-process authority, `Piece`/`TorrentFile` disk-domain ownership (the `InitTorrentFiles` split is now implemented statically by `PROP-2065` in the December 25 continuation), IPC worker cancellation and full Android service-owner device integration. CONC-011/CONC-012 and ANDROID-019 add bounded receiver, queue and service-owner corrections; runtime verification remains pending.
  - Files: `libi2pd_client/Torrents*`, `Datagram.*`, `libi2pd/RouterInfo.*`, `Profiling.*`, `libi2pd/SSU2*`, `privsep/**`, Android service/SAF.
  - Validation: TSan/ASan shutdown, receiver-lifetime, profile, disk-domain and device tests remain mandatory.

- [ ] **[CONC-009]** Synchronize RouterProfile state and canonical cache publication.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `Profiling.h/.cpp` synchronize mutable profile state, return endpoint copies and the winning cache instance, serialize per-profile Save/Load, atomically claim persistence and retain dirty state after failed writes. Cache eviction requires map-only shared ownership; postponed queue inspection is locked. `test-router-profile-race` prepares concurrent mutation/publication/queue and persistence-claim checks for the full manual CTest/TSan matrix.
  - Residual: CONC-010 coordinates process-local storage and final queue draining; cross-process authority, crash-left staging cleanup and external producer quiescence remain open.

- [ ] **[CONC-010]** Coordinate profile storage authority, replacement and shutdown persistence.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Added immutable initialized root authority, serialized profile Save/Load/cleanup, same-directory flushed replacement and draining of postponed updates before final shutdown persistence. Files: `Profiling.*`, `FS.*`, `NetDb.cpp`, `tests/test-router-profile-storage.cpp`. Keep INI names/schema unchanged; prepare isolated temporary-root and failure-path regressions without local execution. Root changes require process restart. Concurrent processes sharing a root are unsupported (Windows/Android ownership enforcement remains open). Cross-process exclusivity, crash-left staging cleanup, kernel/filesystem durability and external producer quiescence remain open; no global separation claim.

- [ ] **[SEC-016]** Remove unsafe C string formatting/concatenation and resolve Boost.Asio scope-ID diagnostics.
  - Priority P1; Status implemented by static analysis; `AddressFormat.h` provides bounded IPv4/IPv6/endpoint formatting with scope IDs, `LogPrint` no longer instantiates Boost's `sprintf`/`strcat` path, `util.cpp` uses bounded `CopyString`, `I18N` uses a checked single-buffer formatter, SOCKS domain buffers reject zero-length/overflow, and `Family`/`Log`/torrent hex formatting handle truncation explicitly. `BOOST_ASIO_HAS_SNPRINTF=1` selects Asio's bounded `snprintf` fallback for scope IDs, while project formatting avoids its remaining `strcat` path; no `strlcpy`/`strlcat` fallback is used because the supported platforms guarantee the selected primitives.
  - Files: `libi2pd/AddressFormat.h`, `libi2pd/Log.*`, `libi2pd/util.*`, `libi2pd/Family.cpp`, `libi2pd/Reseed.cpp`, `i18n/I18N.h`, `libi2pd_client/SOCKS.cpp`, `libi2pd_client/SOCKSAddress.h`, `libi2pd_client/Torrents.cpp`, `build/CMakeLists.txt`, `tests/test-address-format.cpp`, `tests/test-util-copy-string.cpp`, `tests/test-i18n-format.cpp`, `tests/test-socks-address.cpp`, `tests/check-build-system.cmake`, `.agents/audits/security/security-audit.md`, `docs/testing.md`, `docs/dependencies.md`, `docs/build-system.md`, `docs/files-changed.md`.
  - Validation: source/interface inspection and `git diff --check` only; Linux/OpenBSD/Windows/Android compilation, CTest, ASan/UBSan/TSan, fuzzing and manual CI remain pending. No local build, test or validator was run.

## Static lifecycle and maintenance continuation (2026-10-22)

- [ ] **[CONC-011]** Give Datagram receivers identity-bearing teardown and in-flight accounting.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Replaced port-only reset with registration tokens across Datagram, UDP tunnels, SAM, address book and torrent callers. External reset deactivates and drains in-flight invocations outside registry locks; callback-context reset only deactivates and returns false, so owners must defer destruction. Shared destination ownership is required before registration. Replaced callbacks are released outside registry locks. `test-datagram-receiver-lifecycle` prepares identity/fallback, drain, same/cross-slot reset and destructor-reentry coverage. Wire bytes and historical wildcard fallback remain unchanged; embedding teardown and per-caller sanitizer evidence remain open.
- [ ] **[CONC-012]** Close tunnel/netDb message admission during shutdown and drop stopped-generation queues.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `Tunnel.*` and `NetDb.*` coordinate admission and enqueue under a short mutex, serialize lifecycle transitions and drain after joining. NetDb also clears both in-memory throttle maps under their mutex. `test-tunnels-restart` and `test-netdb-stop-admission` prepare accepted/rejected posts, concurrent closing/drain and throttle-reset coverage; the NetDb fixture opens admission with the worker paused and does not exercise full Start. Producers must be quiesced across restart; messages do not carry epochs.
- [ ] **[ANDROID-019]** Fence stale RouterService callbacks and order native teardown across owners.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `ServiceOwnerEpoch` gates all RouterService worker submissions, fences stale listener snapshots and orders accepted old work, mandatory native stop and new-owner work on one process FIFO. Retired submissions reject through existing failure callbacks; stale retirement cannot enqueue a second native stop. JNI stays off the main thread/epoch monitor. `ServiceOwnerEpochTest` prepares latch-based ordering and stale-owner regressions; platform lifecycle/device evidence remains pending.
- [ ] **[TOOL-013]** Preserve maintenance-script error status and path capture.
  - Priority P2; Status Implemented / static; Pending CI tests. Static package root discovery clears CDPATH; SAM version mismatches now return failure. The reported explicit-undef and ShellCheck fixes were already present in HEAD. Manual packaging CI now ShellChecks the six reported maintenance scripts and uses a fake `nc` to check SAM mismatch failure without a live router. No local scripts/linters ran.

- [x] **[TOOL-014]** One destination-key load/store authority.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. New `tools/common/keys.hpp` owns `LoadPrivateKeys` (exact buffer consumption), `SecureBuffer` (wipe on every exit, non-copyable) and `SavePrivateKeys` over the core durable `fs::AtomicWritePrivate` instead of `O_TRUNC`. `keygen`, `offlinekeys`, `b33offlinekeys`, `vain`, `keyinfo`, `regaddr`, `regaddralias`, `regaddr_3ld` and `famtool` use it; the on-disk bytes and 0600 mode are unchanged. `offlinekeys`/`b33offlinekeys` refuse an output that names the input. `autoconf_i2pd` publishes its config through `fs::AtomicWrite` and rejects a NUL in the file name.
  - Files: new `tools/common/keys.hpp`, `tools/{keygen,offlinekeys,b33offlinekeys,vain,keyinfo,regaddr,regaddralias,regaddr_3ld,famtool,autoconf_i2pd}.cpp`.
  - Residual: `famtool` still accepts the historical unused `-o`; per-document/Windows DACL equivalence is not device-tested.
- [x] **[TOOL-015]** Parser, stream and error contracts.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `NameToSigType`/days parsing share `ParseBounded`; `keygen` help exits 0 and a leading-dash filename is rejected; `keyinfo -b` on a non-blindable destination is exit 3 on stderr (not a successful partial listing); `famtool` requires a mode, validates the family alphabet and turns a throwing `RouterInfo` constructor into a value; `regaddr*` validate the record name and use `CryptoGuard`; `regaddr_3ld` trims CR/LF and rejects a multi-line step file; `b33address` reads with a hard cap and rejects NUL/control, with progress on stderr; `i2pbase64` treats padding as terminal even across a 4 KiB chunk boundary; `x25519` uses the core `X25519Keys`.
  - Files: `tools/common/key.hpp`, `tools/{keygen,keyinfo,famtool,regaddr,regaddralias,regaddr_3ld,b33address,i2pbase64,x25519}.cpp`.
  - Residual: usage/errors are not yet on stderr in every remaining tool; no Windows CLI run. (`Signer::Sign` is now `bool` with `SignVerified`; CRY-236 is source-corrected.)
- [x] **[TOOL-016]** Reuse core crypto and C++23 helpers.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. The five local `CryptoGuard` copies are replaced by `common/crypto.hpp` (including `b33address`); `x25519` drops its EVP keygen/deleter code for `i2p::crypto::X25519Keys`; `famtool`/`routerinfo`/`vain`/`verifyhost` use the shared guard; `SecureBuffer` replaces four wipe idioms; `ParseBounded` replaces three `from_chars` blocks.
  - Files: `tools/common/{crypto.hpp,key.hpp,keys.hpp}`, `tools/{b33address,x25519,famtool,routerinfo,vain,verifyhost}.cpp`.
  - Residual: `firewall.hpp` still has a bespoke reserved-range table because the core policy rejects documentation ranges used by fixtures; `vanity.hpp` macros and the `RouterInfo` throwing constructor remain.
- [x] **[TOOL-017]** CMake inventory, packaging parity and new CTest lanes.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Tools no longer link `libi2pdclient` (no tool includes a client header); only `autoconf_i2pd` links `libi2pdlang`; the getopt shim is a Windows-only source and has a host regression; install is one aggregate `install(TARGETS ...)`; test registration is skipped when cross-compiling. New `tests/check-tools-inventory.cmake` compares the CMake list with docs navigation, Debian/RPM packaging and the manual install assertion; `tools-cli` checks exact exit codes/streams/same-file refusal/CRLF records; `tools-getopt` exercises the shim on the host.
  - Files: `tools/CMakeLists.txt`, `tools/test-tools-cli.cmake`, `tools/tests/test-tools-getopt.cpp`, `tests/check-tools-inventory.cmake`, `tests/CMakeLists.txt`, `.github/workflows/build.yml`, `contrib/upstream/tools-files.txt`.
  - Residual: no MSVC tools lane; man pages for the 15 tools remain absent; RPM still hand-installs binaries instead of using the component.

## Static compile/link audit (2026-10-25)

- [x] **[DOC-013]** Complete the Doxygen command and parameter-name guard.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. A static continuation of the `41320539612` source-docs failure found C++ comments using Javadoc inline tags (`{@code ...}`, `{@link ...}`); Doxygen may read `@code` as an opening block with no `@endcode` and abort. Replaced them with backticks in `android/app/src/main/cpp/i2pd_android.cpp`. `check-doxygen-params.pl` now rejects Javadoc inline tags in C/C++ comments, unbalanced `@code`/`@endcode` and `@verbatim`/`@endverbatim`, and a documented `@param` name that the declaration does not contain (array parameters such as `char * argv[]` are parsed correctly). Three negative/positive fixtures and the build-system markers pin the rules. No CI diagnostic for these was observed yet: the lane aborted earlier at CE-068.
  - Files: `android/app/src/main/cpp/i2pd_android.cpp`, `tools/scripts/check-doxygen-params.pl`, `tools/tests/maintenance-checkers.t`, `tests/check-build-system.cmake`, `docs/source-documentation.md`, `docs/development/perl-migration.md`, `docs/ci/{COMPILATION-PATTERNS,REGRESSION-PATTERNS}.md`, `AGENTS.md`, `TODO.md`/`ROADMAP.md`/`PROGRESS.md`.
  - Validation: `doxygen-static` reports zero findings, the 54 maintenance fixtures pass, the registration pin is green and docs links/nav pass. No Doxygen run; the manual source-docs lane remains pending.
- [x] **[DOC-012]** Guard Doxygen cross-references statically.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Run 41320539612 stopped at `privsep/DataStorage.cpp:947`: `@ref mutex` named a data member, which Doxygen does not extract, so the reference was unresolved and `WARN_AS_ERROR` aborted. Fixed `@ref mutex` and `@ref uid` to backticks. `tools/scripts/check-doxygen-params.pl` now resolves `@ref`/`\ref` targets against classes, structs, unions, enums, namespaces, typedefs, usings, macros and callables collected from the Doxyfile roots; a data member or ordinary word fails with `unresolved @ref target`. Three fixtures and the `check-build-system.cmake` marker pin the rule.
  - Files: `privsep/{DataStorage.cpp,Channel.h}`, `tools/scripts/check-doxygen-params.pl`, `tools/tests/maintenance-checkers.t`, `tests/check-build-system.cmake`, `docs/source-documentation.md`, `docs/development/perl-migration.md`, `docs/ci/COMPILATION-ERRORS.md`, `AGENTS.md`.
  - Validation: the checker reports zero findings on the tree, the 46 maintenance fixtures pass and the registration pin is green. No Doxygen run; the source-docs lane remains pending.
- [x] **[DOC-011]** Guard Doxygen partial-parameter documentation statically.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Run 41248772071 stopped at `libi2pd/Elligator.h:33`: `Elligator2::Encode` documented `highY`/`random` but not `key`/`encoded`, and `WARN_AS_ERROR` made the partial documentation fatal. `WARN_NO_PARAMDOC` is disabled, so only functions that name at least one parameter are in scope. Fixed `Encode`/`Decode` and the other 17 findings of the same class from a corrected scan across `///` and `/** */` blocks (`SSU2Session`, `LeaseSet`, `ECIESX25519AEADRatchetSession`, `Crypto`, `AddressFormat`, `TorrentsState`, `TorrentsRPC`, `TorrentsCreator`, `RouterStorage`, `tui/main.cpp` and `getopt.cpp`). New `tools/scripts/check-doxygen-params.pl` is registered as `doxygen-static`, runs in the workflow Perl step, has negative fixtures in `maintenance-checkers.t`, and is pinned by `check-build-system.cmake`; `docs/source-documentation.md` and `perl-migration.md` document it.
  - Files: `libi2pd/Elligator.h`, `SSU2Session.h`, `LeaseSet.h`, `ECIESX25519AEADRatchetSession.h`, `Crypto.h`, `AddressFormat.h`, `libi2pd_client/{TorrentsState.h,TorrentsRPC.h,TorrentsCreator.h}`, `privsep/RouterStorage.h`, `tui/main.cpp`, `tools/common/getopt.cpp`, `tools/scripts/check-doxygen-params.pl`, `tools/tests/*`, `tests/CMakeLists.txt`, `tests/check-build-system.cmake`, `.github/workflows/build.yml`, `docs/{source-documentation,development/perl-migration}.md`, `docs/ci/COMPILATION-ERRORS.md`, `AGENTS.md`, `openi2pd-documentation`/`openi2pd-ci` skills.
  - Validation: compile-free Doxygen scanner, Perl suites, static checkers and docs links pass. No Doxygen run; the manual source-docs lane is still required.
- [x] **[TEST-038]** Echo the product's own diagnostics from every C++ test.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `tests/log-support.cpp` is linked into every target created by `i2pd_add_test()` and installs a synchronous sink on `i2p::log::Log` (`SetSynchronousSink`), so each sanitized record is written to stderr as it happens, in addition to the bounded administrative ring. This is required because an `assert()` abort never prints the ring; the previous two ad-hoc dumps covered only one assertion each. The sink is bounded by `LOG_RECENT_TEXT_LIMIT`, serialized by its own mutex, tries/catches so it cannot change the outcome, and is cleared by an empty function. `OPENI2PD_TEST_LOG_LEVEL` selects the level (default the product `info`). Fuzz targets are deliberately excluded because per-input stderr output would dominate throughput. `test-log-diagnostic-sink` pins synchronous delivery, sanitization, the size bound, ring preservation and removal; `tests/check-build-system.cmake` pins the support source, the API and the documentation. Manual usage is documented in `docs/testing.md`.
  - Files: `libi2pd/Log.{h,cpp}`, `tests/log-support.cpp`, `tests/test-log-diagnostic-sink.cpp`, `tests/CMakeLists.txt`, `tests/check-build-system.cmake`, `docs/testing.md`, `AGENTS.md`, `openi2pd-ci` skill, `TODO.md`/`ROADMAP.md`/`PROGRESS.md`.
  - Validation: compile-free checkers, Perl suites, docs links/nav and `git diff --check` pass. No compiler or CTest was run; the echo and the sink contract remain pending a manual dispatch.
- [ ] **[TEST-037]** Continue the exhaustive static compile/link audit after the 2026-10-26 integration wave.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Parallel reconnaissance covered core C++23, transports/crypto/protocols, privsep, torrents/TUI/tools, Android/JNI/resources and CMake/platform linkage. Confirmed corrections are `RouterStorage.cpp`'s missing RAII `Release()` and `Message`/`ReceivedMessage` mismatch, plus direct standard-library includes in public crypto/transport/streaming/torrent headers and affected translation units. Android's 43 native declarations, AIDL v2 surface and resource references were consistent by inspection and required no source correction. The 2026-10-26 follow-up added the `imsg_get`/`imsgbuf_get` probe, `_GNU_SOURCE`, `OPENSSL_PQ 0`, the SipHash/NTCP2 and SSU2 null guards, the header-include closure, the tools CMake-test escapes and the Android status/reseed/resource fixes.
  - Files: `privsep/RouterStorage.cpp`, `libi2pd/{Crypto,NTCP2,PostQuantum,SSU2,Streaming,Tag,TunnelEndpoint}.h`, `libi2pd_client/{I2PTunnel,Torrents,TorrentsRPC,TorrentsTunnel}.h`, `libi2pd_client/Torrents*.cpp`, `tui/main.cpp`; latest pass: `build/CMakeLists.txt`, `privsep/{Channel,OpenBSDImsg,Supervisor,WindowsIpc}.cpp`, `libi2pd/{Crypto,Queue,Gost,Socks5,Transports,TransportSession,NetDbRequests,Blinding,util}.h`, `libi2pd/{Config,IdentMetrics,NTCP2,SSU2Session}.cpp`, `libi2pd_client/{BOB,TorrentsDHT,SOCKS,ClientContext,MatchedDestination,TorrentPayloadStorage}`, Android status/DaemonWrapper/reseed/resources, `tests/check-build-system.cmake`, `docs/static-build-audit.md`.
  - Validation: source/interface inspection and `git diff --check` only. Linux GCC/Clang, OpenBSD/LibreSSL, OpenSSL 3/4, Windows/MSVC, Android/NDK, `WITH_TORRENTS=ON/OFF`, TUI and storage-worker compilation/tests remain pending manual CI. No compiler, configure, CTest, Gradle, project validator, workflow, commit or push ran.

- [ ] **[TEST-024]** Anticipate compile/link failures across subsystems without local builds.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Six read-only subagents covered core C++23, protocols/crypto/netDb/client, privsep/daemon/IPC, torrent/TUI/tools, Android Java/JNI/resources and CMake/linking. Confirmed defects corrected: `daemon/I2PControl.cpp` namespace brace and `steady_timer::cancel()` arity, missing direct `<cstdio>`/`Crypto.h`/OpenSSL includes, `ip::port_type` above the Boost 1.74 floor, dead `NetDb::ManageRequests` and UDP client cleanup declarations, Windows `CheckLanguage(RC)`/`version.h` include, `CURSES_LIBRARY` wide-entry probe, `I2PD_HAVE_SSL_SET1_DNSNAME`/`I2PD_HAVE_OPENSSL_MLKEM_H` probes with `Crypto.h` fallbacks, `I2PD_INSTALL_CONFIG`, and APK reseed-certificate evidence.
  - Warning fixes: `str_rmatch` removal, PQ `token` scope, `MAX_RESEED_ENTRIES` entry bound, unused `deny` capture, the deprecated `SSL_set1_host` branch, the Windows rollback-lambda capture, Windows `closeSyslog`, and the JNI `jsize`/`size_t` comparison.
  - Torrent/lifetime fixes: administrative posts capture `weak_from_this().lock()`, the no-destination shutdown stops owned storage workers, and generated metainfo values use a stable `std::deque`. TUI retries UTF-8 `LC_CTYPE` and undefines `KEY_F1..KEY_F12`.
  - Files: `daemon/{I2PControl.cpp,Daemon.cpp,UPnP.h}`, `libi2pd/{Crypto.h,PostQuantum.h,Reseed.cpp,RouterInfo.cpp,NetDb.hpp,Log.cpp}`, `libi2pd_client/{HTTPProxy.cpp,UDPTunnel.h,Torrents.cpp,TorrentsTunnel.cpp}`, `privsep/LinuxSandbox.cpp`, `tui/{main.cpp,TerminalUnix.cpp}`, `android/app/src/main/cpp/i2pd_android.cpp`, `build/CMakeLists.txt`, `tests/{check-build-system.cmake,check-packaging.cmake}`, `contrib/openbsd/port/Makefile`, `.github/workflows/build.yml`, `docs/build-system.md`, `docs/static-build-audit.md`.
  - Residual: `I2PControlService::Stop()` caller-thread socket close (deadline timers now cancelled), OpenBSD port `WANTLIB`/`CMAKE_INSTALL_SYSCONFDIR`, `i2pd_privsep` macro parity, Android D8/R8 dexing and `java25-probe`, and the PARITY-014 feature backlog. (`TorrentsTunnel::InitTorrentFiles` disk-domain mutation was later closed statically by `PROP-2065` in the December 25 continuation.)
  - Follow-up static corrections: throttle mutex; `Tag` call-operator in the throttle regression; SAM `LISTEN_PROTOCOL` on single RAW sessions; escaped `\${I2PD_CAPABILITY_DEFINITIONS}` marker and late success message in `build-system-static`; command-line rejection and buffer cleansing for proxy credentials; AGP-resolved R8 probe and universal/arm64 APK selection.
  - Validation: source/interface inspection and `git diff --check` only. No compiler, CMake configure, CTest, Gradle, validator, workflow dispatch, commit or push ran.

## Tunnel, I2NP and garlic continuity (2026-10-26, static)

Read-only audits of tunnel construction, tunnel pools/timers, I2NP dispatch and
garlic/ratchet state against I2P Java 2.14.0 preceded these rows. Everything
below is Implemented / static, Pending CI compilation and Pending CI tests; no
compiler, CTest, sanitizer, fuzzer, Java peer, live tunnel or workflow run
exists.

- [ ] **[TU-107]** Bound the tunnel build record table and fail the build closed.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. `PlanTunnelBuildRecords()` is the single authority for the hop/record mapping: a path longer than `MAX_NUM_RECORDS`, or an inbound path that cannot also hold the phony record, fails with `eTunnelStateBuildFailed` before a byte is written (this closed a heap out-of-bounds write indexed by `recordIndicies[]`). `ClampTunnelLength()` clamps the configured hops and variance in the constructor, in `Reconfigure()` and in selection (inbound reserves the phony slot); `CreateBuildRequestRecord()` now takes the record count, validates `recordIndex`, returns `bool` and zeroes the whole record on any failure.
  - Files: `libi2pd/TunnelBase.h`, `libi2pd/Tunnel.{h,cpp}`, `libi2pd/TunnelConfig.{h,cpp}`, `libi2pd/TunnelPool.{h,cpp}`, `tests/test-tunnel-build-records.cpp`.
- [ ] **[TU-108]** Fail-closed build-record encryption and exact build replies.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `EncryptECIES()`/`CreateBuildRequestRecord()` return failure when the provider cannot produce an ephemeral key, when the X25519 agreement fails or when AEAD encryption fails; the clear-text secret is cleansed and the entire record is zeroed so no partial record is relayed. The phony record also refuses to name a missing router identity or a keyless ephemeral pair. The creator records the advertised record count and rejects a reply with a different count or any trailing/short byte.
  - Files: `libi2pd/TunnelConfig.{h,cpp}`, `libi2pd/Tunnel.{h,cpp}`, `tests/test-tunnel-build-records.cpp`.
- [ ] **[TU-109]** Transit build replay filter, build expirations and exact build sizes.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Short and variable transit build handlers require an exact payload size, derive the per-request reply key before tunnel creation and reject a repeat inside a bounded 8-minute/4096-entry decaying window (keys are never logged). Relayed requests carry Java's ~25 s expiration and replies ~60 s instead of the generic 8 s. A failed `CreateI2NPMessage()` is no longer relayed or replied to. The filter is per `TransitTunnels` instance and cleared on `Stop()`.
  - Files: `libi2pd/TransitTunnel.{h,cpp}`, `tests/test-transit-tunnel-build-replay.cpp`.
- [ ] **[TU-110]** Peer admission parity for fresh selection and tunnel reuse.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. One `IsRouterUsableForTunnel()` predicate now covers blocklist, runtime bans, revocation/unreachability, missing transports, the bad-profile rule (non-creating lookup), the version floor, congestion, ECIES identity and the endpoint/gateway family rules; fresh selection, explicit peers and reused paths all call it, and a recreated path is refused when the old tunnel failed or already carries a test strike. `ValidatePeers()` takes the direction so the role matches.
  - Files: `libi2pd/TunnelPool.{h,cpp}`, `libi2pd_client/MatchedDestination.cpp`, `tests/test-tunnelpool-reuse-policy.cpp`.
- [ ] **[TU-111]** Tunnel pool build accounting, backoff ladder and timed tests.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. In-flight builds count against the pool target, consecutive failures reduce the next round (3 → 2 at four failures, → 1 at eight) and raise the delay between rounds from 10 s to a 240 s cap, reset on success. Tunnel tests persist across management ticks with a per-hop deadline (7.5–15 s), fail only on the third consecutive strike, keep the strike counter independent of the tunnel state so inbound traffic cannot resurrect a test-failed tunnel, and skip testing an inbound tunnel that carried traffic within 40 s. `TestFailed` tunnels are never advertised in a LeaseSet.
  - Files: `libi2pd/TunnelPool.{h,cpp}`, `libi2pd/Tunnel.{h,cpp}`, `libi2pd/TunnelEndpoint.{h,cpp}`, `tests/test-tunnelpool-build-backoff.cpp`, `tests/test-tunnelpool-test-timing.cpp`, `tests/test-tunnelpool-zero-hop.cpp`.
- [ ] **[TU-112]** Tunnel selector lifetime, far-end masks and bounded queues.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. The custom peer selector is stored as a `TunnelPeerSelectorHandle` (pointer plus weak owner); `TrySelectPeers()` pins the owner for the whole call outside the pool mutex, which removed a use-after-free of a released selector. The three fallback builders pass the peer's real `CompatibleTransports` mask instead of a zero mask from a `false` argument. The inbound tunnel queue is bounded (`PutIfBelow`, 8192) with a drop counter, exact 1028-byte tunnel data messages are required at the endpoint/transit handlers, fragment reassembly keeps Java's 45 s window and a duplicate fragment below `nextFragmentNum` is dropped rather than stored. The latent `GetLowestLatency*Tunnel(exclude)` and first-hop fallback bugs are fixed.
  - Files: `libi2pd/Tunnel.{h,cpp}`, `libi2pd/TunnelPool.{h,cpp}`, `libi2pd/TunnelBase.h`, `libi2pd/TunnelEndpoint.{h,cpp}`, `libi2pd/TransitTunnel.{h,cpp}`, `libi2pd_client/MatchedDestination.{h,cpp}`, `tests/test-tunnel-peer-selector-lifetime.cpp`, `tests/test-tunnels-inbound-queue.cpp`, `tests/test-tunnel-endpoint-fragments.cpp`.
- [ ] **[I2NP-011]** Apply the Java 2.14.0 dispatcher window and duplicate suppression.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `HandleI2NPMessage()` drops a message whose expiration is older than 90 s or further than 240 s in the future before any handler runs (`TunnelData` keeps its endpoint/IV policy), then applies a bounded two-generation duplicate filter keyed by message ID, expiration second and a router salt (`DecayingHashSet` TIME_MASK form). Cloves are excluded because each destination has its own clove filter with a different salt. Drops are counted and logged at a throttled rate.
  - Files: `libi2pd/I2NPProtocol.{h,cpp}`, `tests/test-i2np-dispatch-policy.cpp`, `tests/fuzz/fuzz-i2np-policy.cpp`.
- [ ] **[I2NP-012]** Strict I2NP allocation, DeliveryStatus and DataMessage lengths.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. `CreateI2NPMessage()` returns `nullptr` on overflow instead of a header-less message with a stale length; every network-derived caller checks it. `DeliveryStatus` requires exactly 12 payload bytes and a `DataMessage` requires its declared length to cover the whole payload (no ignored trailing bytes). Parse-error logging on the tunnel/I2NP/garlic paths is throttled so a hostile peer cannot flood the log.
  - Files: `libi2pd/I2NPProtocol.{h,cpp}`, `libi2pd/Destination.{h,cpp}`, `libi2pd/RouterContext.cpp`, `tests/test-i2np-dispatch-policy.cpp`.
- [ ] **[GAR-005]** Garlic session serialization, bounded clove queue and clove grammar.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `GarlicRoutingSession` state (`m_StateMutex`) serializes wrapping, lease-set status, tag/ACK state and shared paths; the provider `HKDFContext` is per-thread so concurrent tag generation cannot share derivation state. `GarlicDestination::CleanUp()` swaps every map under its own lock and destroys sessions outside them. The destination garlic queue is bounded (256, oldest dropped and counted). A clove payload must announce 1..32 cloves, a stale or foreign clove is skipped while the walk continues, a replayed clove is dropped by a per-destination filter, the tunnel-only allowlist applies only to `fromTunnel` garlic, the ElGamal tag budget no longer discards the payload, `DESTINATION` cloves are hash-checked and ROUTER-mode ratchet cloves are explicitly rejected. `CleanupExpiredTags()`/`SetLeaseSetUpdated()` no longer call session methods while holding `m_SessionsMutex`.
  - Files: `libi2pd/Garlic.{h,cpp}`, `libi2pd/ECIESX25519AEADRatchetSession.{h,cpp}`, `libi2pd/Destination.{h,cpp}`, `libi2pd/RouterContext.cpp`, `tests/test-garlic-clove-policy.cpp`.
- [ ] **[CONC-014]** Remove the destination-session lock inversion and stop cross-thread raw state reads.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Session methods take the session state lock; a session that registers itself with its destination takes that state lock before `m_SessionsMutex`. `CleanupExpiredTags()` and `SetLeaseSetUpdated()` therefore snapshot the maps and call the sessions (and erase/terminate) outside the map lock, with an identity re-check before erasing. `GetRemoteStaticKey*`, `IsReadyToSend()` and `IsResponseRequired()` are state-locked. `IsTerminated()`/`IsExhausted()` stay atomic so the tag-budget path does not take the state lock. This is a static analysis; no TSan run exists.
  - Files: `libi2pd/Garlic.cpp`, `libi2pd/ECIESX25519AEADRatchetSession.h`, `tests/test-garlic-clove-policy.cpp`.

## SAM, I2CP, streaming and datagram continuity (2026-10-26, static)

Four read-only audits (SAM bridge, I2CP client, streaming state machine,
Datagram1/2/3) against I2P Java 2.14.0 preceded these rows. Everything below is
Implemented / static, Pending CI compilation and Pending CI tests; no compiler,
CTest, sanitizer, fuzzer, Java peer, SAM client or device run exists.

- [ ] **[SAM-122]** Separate the SAM listen port from the local forward port.
  - Priority P1 (interop); Status Implemented / static. `PORT` now only names the local UDP forward endpoint; the I2CP receive port comes from `LISTEN_PORT` and defaults to 0 (PORT_ANY) for a v3 single session, as Java `SAMv3RawSession/SAMv3DatagramSession` do. Previously `SESSION CREATE STYLE=RAW PORT=7666` registered the receiver on I2CP port 7666, so a peer sending to port 0 was silently dropped (`RAW RECEIVED` never fired).
  - Files: `libi2pd_client/SAM.{h,cpp}`, `tests/test-sam-subsessions.cpp`.
- [ ] **[SAM-123]** Bounded SAM control plane, deadlines and secret redaction.
  - Priority P1 (security). `SAM_MAX_CONTROL_CONNECTIONS` (64) with exactly-once release; 60 s HELLO deadline; after HELLO the socket is not closed for idleness (Java calls `setSoTimeout(0)`), only a partially received command line is bounded (180 s). The SESSION CREATE line (which carries `DESTINATION=<private keys>`), the HELLO line (`USER`/`PASSWORD`) and datagram payloads are never logged; AUTH and malformed HELLO now get `RESULT=I2P_ERROR` replies instead of a silent close.
  - Files: `libi2pd_client/SAM.{h,cpp}`, `tests/test-sam-control-framing.cpp`, `tests/check-control-security.cmake`.
- [ ] **[SAM-124]** SAM 3.2/3.3 command semantics and error codes.
  - Priority P1 (interop). `STREAM ACCEPT`/`STREAM FORWARD` are mutually exclusive per listen port (`RESULT=ALREADY_ACCEPTING`); FORWARD is port-scoped; missing ID is `I2P_ERROR "ID not specified"`; connect timeout is `RESULT=TIMEOUT`; duplicate parameter keys close the connection; bare `SILENT`/`HEADER`/`KEY` mean true; SEND on an unknown/wrong-type session closes like `SAMv1Handler`; a malformed HELLO gets `HELLO REPLY RESULT=I2P_ERROR MESSAGE=…` while an unparsable MIN/MAX bound is `NOVERSION` (Java's `chooseBestVersion` returns null).
  - Files: `libi2pd_client/SAM.{h,cpp}`, `tests/test-sam-control-framing.cpp`, `tests/test-sam-version.sh`.
- [ ] **[SAM-125]** Per-style listen protocol and per-send datagram framing.
  - Priority P1 (interop). The 2.14.0 subsession key is `(STYLE, listenProtocol, LISTEN_PORT)` with 17/19/20 for DATAGRAM/DATAGRAM2/DATAGRAM3, so the three versions may share one port; receivers are registered under that protocol (identity for 17/19, sender-hash for 20). RAW `LISTEN_PROTOCOL` rejects 6/17/19/20. Sends pass the subsession version so a DATAGRAM3 socket never emits Datagram1 framing.
  - Files: `libi2pd_client/SAM.{h,cpp}`, `libi2pd/Datagram.{h,cpp}`, `tests/test-sam-subsessions.cpp`, `tests/test-datagram-version-dispatch.cpp`.
- [ ] **[SAM-126]** Re-arm queued ACCEPTs and protocol-aware teardown.
  - Priority P1 (liveness). Terminating the armed acceptor (or a FORWARD socket) re-arms the oldest queued ACCEPT for the same port instead of stranding it; a queued ACCEPT is never armed on another port's streaming destination.
  - Files: `libi2pd_client/SAM.{h,cpp}`, `libi2pd/Streaming.{h,cpp}`.
- [ ] **[I2CP-112]** Resolve `.b33.i2p` and implicit long-label names.
  - Priority P1 (interop). `AddressBook::GetAddress` now strips an explicit `.b33.i2p`/`.b33.i2p.alt` suffix or treats a final label longer than `B33_ADDRESS_THRESHOLD` (and at most `B33_LABEL_MAX_LENGTH`) as a blinded destination; invalid base32, reserved flags, unblindable types and short labels behind the suffix fail instead of falling through to base32/base64 or the `www.` alias.
  - Files: `libi2pd_client/AddressBook.{h,cpp}`, `tests/test-i2cp-b33-lookup.cpp`.
- [ ] **[I2CP-113]** Consume BlindingInfo (type 42) client-auth material.
  - Priority P1 (interop). The registry now has a bounded, pruned reader keyed by the unblinded signing key and a blinded-key lookup; the HostLookup path passes the 32-byte DH private key or PSK to the new `RequestDestinationWithEncryptedLeaseSet(blinded, complete, secret, len)` overload, which prefers it over the session `i2cp.leaseSetPrivKey`. Keys and secrets are never logged.
  - Files: `libi2pd_client/I2CP.{h,cpp}`, `libi2pd/Destination.{h,cpp}`, `tests/test-i2cp-blinding-info.cpp`.
- [ ] **[I2CP-114]** Java HostReply result codes.
  - Priority P1 (interop). `SendHostReplyMessage` carries a result code: 2/3/4 (secret/key/both required) when the BlindingInfo announces auth but no usable material exists, 5 (decryption failure) on a store-key/decryption mismatch, 6 (leaseset lookup failure) on timeout/no LeaseSet, 1 (failure) on malformed input. Success remains byte-identical.
  - Files: `libi2pd_client/I2CP.{h,cpp}`, `tests/test-i2cp-blinding-info.cpp`.
- [ ] **[I2CP-115]** I2CP control-plane admission and read deadlines.
  - Priority P1 (security). `i2cp.maxconnections` (default 50, hard 2048) and `i2cp.maxsessions` (default 512, hard 4096) with clean refusal; a connection slot is released exactly once; the protocol-byte, header and body reads are asynchronous with cancellable 30 s deadlines, and the synchronous `available()`/`read()` fast path is gone. Idle established connections are not killed.
  - Files: `libi2pd_client/I2CP.{h,cpp}`, `libi2pd/Config.cpp`, `tests/test-i2cp-session-lifecycle.cpp`.
- [ ] **[I2CP-116]** LeaseSet create/reconfigure validation and send statuses.
  - Priority P2. CLS1 derives the signing-key length from the identity, requires a matching destination, validates the embedded LeaseSet signature and the advertised ElGamal key, and remains DSA-only (fail closed, tracked). CLS2 stops reading a key-count byte for a MetaLeaseSet2, follows the `i2cp.leaseSetEncType` preference order and compares derived public keys (X25519 family). `SendMessageExpires` preserves the expiration and returns status 14 (expired) or 10/11 for a bad session/message instead of a silent drop.
  - Files: `libi2pd_client/I2CP.{h,cpp}`, `tests/test-i2cp-blinding-info.cpp`.
- [ ] **[STR-113]** Streaming accept lifetime and acceptor chain.
  - Priority P0/P1 (memory/UX). `AcceptStream(timeout)` no longer captures stack references (a timed-out accept could write through a dangling lambda); it uses shared sync state and unregisters on timeout. Acceptors are an explicit registration list with a token, `RemoveAcceptor(token)` removes one and `ResetAcceptor()` completes every armed waiter with `nullptr` instead of silently dropping the chain.
  - Files: `libi2pd/Streaming.{h,cpp}`, tests `test-streaming-accept-timeout`, `test-streaming-accept-race`.
- [ ] **[STR-114]** Streaming duplicate-SYN and rejection behaviour.
  - Priority P1. A bounded 128-entry/120 s recently-closed set drops a retransmitted SYN for a finished incoming stream (no resurrection, no second application connection) and answers it with a signed RESET. Over-limit, throttled and backlog-full SYNs also get one signed RESET instead of silence.
  - Files: `libi2pd/Streaming.{h,cpp}`, tests `test-streaming-recently-closed`, `test-streaming-overlimit-reset`.
- [ ] **[STR-115]** Streaming post-close send and handler races.
  - Priority P2. No data packet is emitted after CLOSE/RESET (writes fail with `operation_aborted`, queued reads stay readable for half-close); the pong handler is snapshotted under the acceptor mutex; a duplicate SYN no longer resets the routing path; acceptor decision/dequeue/queue insertion happen under one lock so a stream is never orphaned. TF-049's failed send-state assertion was caused by the test reusing a stopped `io_context`; its fixture lifecycle is corrected, pending CI.
  - Files: `libi2pd/Streaming.{h,cpp}`, `tests/test-streaming-sendstate.cpp`.
- [ ] **[DG-111]** Per-send Datagram1/2/3 framing.
  - Priority P1 (interop). `eDatagramDefault` plus a `version` parameter on `SendDatagram`/`SendDatagramTo`; an explicit version overrides the destination-wide default, so a DATAGRAM3 SAM subsession on a destination first created as V1 emits protocol 20/Datagram3 instead of protocol 17.
  - Files: `libi2pd/Datagram.{h,cpp}`, `tests/test-datagram-version-dispatch.cpp`.
- [ ] **[DG-112]** Protocol-aware datagram receivers and no cross-subsession promotion.
  - Priority P1 (privacy). Identity and sender-hash receivers are keyed by `(protocol, port)` with 0 as the catch-all; Datagram1/2/3 dispatch to 17/19/20; a port-specific registration no longer becomes the destination-wide wildcard, so an unregistered port is dropped instead of delivered to another subsession. Raw registration refuses 6/17/19/20 and a 0xff protocol byte is normalised to 0.
  - Files: `libi2pd/Datagram.{h,cpp}`, tests `test-datagram-dispatch`, `test-datagram-receiver-lifecycle`.
- [ ] **[DG-113]** Datagram parser/session state safety.
  - Priority P2. Options are per call (the receiver no longer sees a buffer the next datagram overwrites), the deflator/inflator are mutex-guarded, the message pool is thread-safe for SAM sends, and a datagram session serializes its send queue/routing/LeaseSet state. All-zero signatures and malformed offline sections are dropped instead of published.
  - Files: `libi2pd/Datagram.{h,cpp}`.

## Privilege-separation continuation: capability invariant and data storage (2026-10-26, static)

Read-only audits of the supervisor, storage workers, network path, crypto/log
workers and the core's remaining write authority preceded these rows. The
audits confirmed that every worker is network-free, but that the router core is
the only process still combining external sockets with persistent writes.
Everything below is Implemented / static, Pending CI compilation and Pending CI
tests; no compiler, CTest, sanitizer, fuzzer, OpenBSD/Windows runtime or live
peer run exists.

- [ ] **[PRIVSEP-018]** Bind a worker role to its spawner.
  - Priority P0 (security); Status Implemented / static. `SpawnWorker*` generates a 16-byte CSPRNG nonce and writes `[role-id u8 | nonce 16]` into an anonymous pipe before `fork()`; the child reads it from fd 5, closes fd 5, and validates the role before touching the channel or applying its sandbox. The record never appears in `argv`, `environ`, a log line or the protocol channel, so a same-UID process can no longer invoke `--privsep-worker <role> 3` with its own socketpair and adopt a role. Descriptor contract is 3 = channel, 4 = inherited root (OpenBSD), 5 = one-shot identity, ≥6 closed.
  - Files: `privsep/Worker.{h,cpp}`, `privsep/RunWorker.{h,cpp}`, tests `test-privsep-worker-identity`.
  - Residual: `WorkerHello` is a first-frame record on a pipe, not a kernel-attested credential; a same-UID process that can already ptrace/read another process's fds is out of scope.
- [ ] **[PRIVSEP-019]** Data-storage worker for hash-named runtime artifacts.
  - Priority P0 (invariant); Status Implemented / static. New `EndpointRole::DataStorage` and protocol v3 (still accepting v1/v2) with `ConfigureDataStorage`/`DataStorageRequest`/`DataStorageReply`; `DataStorageClient` + `RunDataStorageWorker` own `netDb/r*/routerInfo-<b64>.dat`, `peerProfiles/p*/profile-<b64>.txt` and `destinations/<b32>.<type>.dat` under a validated root with canonical-name checks, 8 fixed staging slots, an atomic no-follow replace and 0600 for key material. `libi2pd/PersistentStorage` exposes `StorageArtifact`, `WriteArtifact`/`RemoveArtifact` and `InstallArtifactStorage`; `privsep.artifacts=true` makes the worker the only writer (netDb persistence, profiles and destination key saves), with no local fallback after an installed writer failure and a fail-closed path when the worker is unavailable. `RouterContext` retains the last `router.info`/fixed-file save on failure instead of silently dropping it.
  - Files: `privsep/{Protocol.h,DataStorage.*,RouterStorage.cpp}`, `libi2pd/{PersistentStorage.*,NetDb.cpp,RouterInfo.*,Profiling.cpp,Destination.cpp,RouterContext.cpp,Config.cpp}`, `daemon/Daemon.cpp`, `build/CMakeLists.txt`, tests `test-datastorage-{protocol,worker,client}`, `test-artifact-storage`, extended `test-netdb-persistence`/`test-router-profile-storage`.
  - Residual: startup/read paths are still direct in the core; garlic tags, address book, torrent state, `router.keys` bootstrap and config remain core-written; OpenBSD cannot respawn a dead data worker after the runtime pledge (writes fail closed until restart); Windows/Android keep today's behaviour.
- [ ] **[PRIVSEP-020]** Restartable, generation-fenced storage clients.
  - Priority P1 (recovery); Status Implemented / static. `RouterStorageClient` no longer keeps a sticky `ready` flag: a failed send/recv marks the client restartable, a restart bumps the generation, request IDs are fenced per generation, stale replies are discarded, id exhaustion returns `Busy` instead of killing the client, and no ambiguous write is replayed. `DataStorageClient` uses the same rule with bounded backoff (250 ms→30 s, 8 attempts in 60 s, stable reset after 60 s). The supervisor publishes a bounded `SupervisorStatus` (state/generation/restarts/dropped records/reason) and classifies a future torrent-broker request id as a typed `BadField` rejection that keeps the channel.
  - Files: `privsep/RouterStorage.cpp`, `privsep/DataStorage.cpp`, `privsep/Supervisor.{h,cpp}`, tests `test-datastorage-client`, `test-privsep-supervisor`.
  - Residual: the core's own monitor and the supervisor still both track log-worker restarts; the status snapshot is process-local and not yet exposed through TUI/IPC.
- [ ] **[PRIVSEP-021]** Capability matrix and log-worker hardening.
  - Priority P1 (security); Status Implemented / static. `privsep/Capabilities.h` is the single role×capability matrix with the invariant "no role may combine `ExternalNetwork` with `PersistentWrite`", the target core row without the write bit and an explicit legacy row with it; `IsRoleCapabilitySafe`/`ValidateCapabilityMatrix` are compile-time/test-checked. The log worker sanitises UTF-8 and C1 controls, redacts known secret keys, caps the file sink at 64 MiB with one notice and no rotation, and sends from a channel snapshot outside the log mutex; drop counters are exposed.
  - Files: `privsep/Capabilities.h`, `privsep/LogWorker.{h,cpp}`, `privsep/Supervisor.{h,cpp}`, tests `test-privsep-capabilities`, `test-privsep-supervisor`, extended `test-privsep-log`.
  - Residual: no fd-based log sink in production, no log rotation, Windows has no log worker, and the two capability vocabularies (`libi2pd/PersistentStorage.h` and `privsep/Capabilities.h`) must not diverge.
- [ ] **[PRIVSEP-022]** Next phases: network worker, crypto signing worker, core lockdown.
  - Priority P0/P1; Status Missing. Audits rank the network slices as listener-only handoff (~600 LOC, lowest risk), then connect handoff, then a full transport worker (needs the router signing key or a signing oracle, netDb-over-IPC and a bulk data path). The crypto worker's first useful slice is a remote signer (`CryptoSign`/`CryptoSignReply`) with per-identity handles and no network/write authority; the fallible `Signer::Sign`/`SignVerified` prerequisite now exists (CRY-236). Ratchet/tag operations must stay in-process for latency and anonymity. The core can additionally install a write-denying Landlock profile after init (`privsep.core_write_lockdown`) once residual writes are delegated. OpenBSD needs `sendfd` in the network policy and a post-pledge respawn design; Windows needs a `--privsep-worker` entry, a `RunWorker` backend and `WSADuplicateSocketW` handoff; the OpenBSD broker should reject `relative == "."` and a second worker per instance.
  - Reference: `privsep/LinuxSandbox.cpp`, `privsep/OpenBSDSandbox.cpp`, `privsep/WindowsIpc.cpp`, `libi2pd/NTCP2.*`, `libi2pd/SSU2.*`, `libi2pd/Transports.*`, `libi2pd/Signature.h`.

## IPC consolidation continuation (2026-10-26, static)

Four read-only audits (serialization/registry, channel/recovery, per-role
authorization, platform backends plus fuzz coverage) preceded these rows. The
audits confirmed that the frames themselves were bounded but that role policy
was duplicated, decoder failures were terminal, reply direction was implicit,
the Windows receive path killed idle workers, and a pre-opened log descriptor
was not bound to the configured path. Everything below is Implemented / static,
Pending CI compilation and Pending CI tests.

- [ ] **[PRIVSEP-023]** Single message registry and typed per-type limits.
  - Priority P0 (security); Status Implemented / static. `privsep/Protocol.h` now owns one `MessageSpec` row per type with `{minVersion, direction, receiving roles, payload ceiling, descriptor policy}`; `Encode`/`Decode`/`AllowsOperation`/`DescriptorPolicyFor` all derive from it and a `constexpr ValidateMessageRegistry()` static assertion requires a contiguous table with sane ceilings. The hand-written role switch is gone. `EndpointRole::Core` makes reply direction explicit: a worker role receives request-direction types only and the requesting side reply types only. Version 4 adds the advisory `Cancel`; a type carried in a header older than its `minVersion` is `UnsupportedVersion` (no downgrade reinterpretation). Per-type ceilings replace the single 64 KiB check, so `Ping` is empty and a log/config/storage frame has its own bound.
  - Files: `privsep/Protocol.h`, tests `test-privsep-authorization` (new), extended `test-privsep-protocol`/`test-datastorage-protocol`.
  - Residual: a decoded `Message` still owns one payload copy (the decoder returns an owning frame so no view outlives the transport buffer); removing it needs a buffer-owning frame type. There is still no explicit hello/version-negotiation frame; compatibility is per frame. The OpenBSD `imsg` adapter cannot carry a frame above `MAX_IMSGSIZE` (16 KiB), so the 32 KiB `RouterStorageRequest` ceiling is POSIX/Windows-only until chunking exists. `ConfigureTorrentStorage` still has a dual core→broker/worker schema.
- [ ] **[PRIVSEP-024]** Endpoint enforcement, descriptor policy and recoverable faults.
  - Priority P0 (security); Status Implemented / static. `Channel` has `EnforcementPolicy::{Transport,Endpoint}`. A serving endpoint (log, router/data/torrent storage, supervisor, broker) enforces the registry's descriptor presence/kind policy, closes a rejected descriptor, answers an *attributable* frame fault with a typed `Error` correlated by request id, and tolerates at most `MAX_PROTOCOL_VIOLATIONS` (8) such faults before exit. A record is only attributable when magic, version and declared length agree, so a corrupt header cannot choose a request id. Credential and ancillary failures stay fatal. Workers no longer exit on a wrong-role or malformed frame: router/torrent storage, the log worker, the supervisor and the broker all reply with a bounded `NotAuthorized`/`BadField` instead. A duplicate `ConfigureLog` is a bounded refusal, not a teardown.
  - Files: `privsep/Channel.{h,cpp}`, `privsep/{LogWorker,RouterStorage,TorrentStorage,DataStorage,Supervisor}.cpp`, tests extended `test-privsep-log`/`test-privsep-supervisor`.
  - Residual: `Cancel` is advisory only (synchronous single-flight workers cannot roll back an applied mutation); the client drains the reply and reports `Busy` without replay. There is no per-request in-flight table with explicit cancellation acknowledgement. Backpressure is deadline- and credit-based (one reader, single-flight, bounded fault budget, kernel socket buffer); there is no user-space queue or explicit credit window.
- [ ] **[PRIVSEP-025]** Windows parity and log capability binding.
  - Priority P1 (security); Status Implemented / static. A Windows message-mode receive timeout now returns an empty result and keeps the pipe (every polling worker previously exited after one idle period). The Windows decoder applies the same attributable-fault rule with its own bounded budget, and `WindowsAllowsOperation` delegates to the shared registry instead of a second switch (retaining only the "no descriptor channel ⇒ no `ConfigureLogFd`" limitation). A pre-opened log descriptor is bound to the configured path by dev/inode identity, owner and single link count before `fchmod`/sandbox, so the core cannot turn the log worker into an arbitrary same-UID write primitive.
  - Files: `privsep/WindowsIpc.{h,cpp}`, `privsep/LogWorker.cpp`.
  - Residual: Windows daemon wiring/`--privsep-worker` and a bound shell accept path remain pending; Windows has no descriptor equivalent, so `ConfigureLogFd` stays POSIX-only. The log sink is still path-based in production (the supervisor/worker opens it), with no fd-based sink or rotation.
- [ ] **[PRIVSEP-026]** Fuzzing and authorization regressions.
  - Priority P1 (verification); Status Validated by CI on `79cf34a95` (historical evidence); current audit changes Pending CI. `fuzz-privsep-protocol` exercises `Decode`, `InspectFrame`, payload decoders and round-trip agreement; `test-privsep-authorization` pins registry completeness, role×direction, descriptor policy, versions/ceilings, Cancel codec and attributable-fault classification. Both passed in historical runs (fuzz smoke 15/15, native CTest).
  - Files: `tests/fuzz/fuzz-privsep-protocol.cpp`, `tests/test-privsep-authorization.cpp`, `tests/CMakeLists.txt`, `tests/check-control-security.cmake`.
  - Residual: current worktree changes require fresh manual CI; live descriptor-kind worker testing remains limited to the Linux IPC/local test boundary.

## OpenBSD supervised-start continuation (2026-10-26, static)

Four read-only audits (storage worker/broker, process startup/credentials, IPC
and pledge/unveil) preceded this increment. They found four P0 defects: the
core startup pledge lacked `recvfd` (so the runtime `recvfd` was silently
ignored and the first supervised handoff would abort), the supervisor had
`exec` with no unveil (an exec'ed image would run unsandboxed), there was no
credential-drop machinery at all, and `ExecutablePath()` trusted `$PATH` with a
`/proc/self/exe` fallback that does not exist on OpenBSD. Everything below is
Implemented / static, Pending CI compilation and Pending CI tests.

- [ ] **[OPENBSD-SBX-8]** Supervisor/broker unveil lockdown and pledge window.
  - Priority P0 (sandbox escape); Status Implemented / static. The log supervisor and the storage broker now pre-resolve their own executable, `unveil(exe,"x")` + lock and pledge `stdio proc exec` / `stdio proc exec sendfd`: no `unix`, no `rpath/wpath/cpath`, no descriptor reception and no network. `execve` can only reach the frozen image; the new image starts without unveils (per `execve`/`unveil`) and installs its own policy. `ApplyOpenBSDPolicy` always passes `OPENBSD_PLEDGE_EXECPROMISES = nullptr`; the core startup set (shared table) adds `recvfd` and `id` when a worker identity is configured, the runtime set is rebuilt from the same table and startup aborts if it is not a strict subset. The pledge-file parser is shared, subset-only and rejects comments/blank lines and dangerous runtime promises. `openbsd.unveil_file` rejects relative/`/` entries. The broker pins 0/1/2 to `/dev/null`, charges every spawn attempt to the launch window, uses per-phase timeouts and stops a half-configured child.
  - Files: `privsep/OpenBSDSandbox.{h,cpp}`, `privsep/Supervisor.{h,cpp}`, `daemon/Daemon.cpp`, `daemon/UnixDaemon.cpp`, `tests/test-privsep-openbsd-policy.cpp`.
  - Residual: the broker keeps `relative == "."` for torrent compatibility (delegates the whole datadir); rejecting it needs a dedicated `<datadir>/torrents` root. The core still holds startup `exec` for the log supervisor and broker but loses it at runtime.
- [ ] **[OPENBSD-SBX-9]** Worker credentials, spawn identity and descriptor hygiene.
  - Priority P0 (root workers); Status Implemented / static. `privsep.user`/`privsep.group` are resolved once with bounded `getpwnam_r`/`getgrnam_r` before the startup pledge; uid 0 is rejected. The forked child calls `setgroups(0,nullptr)`, `setgid`, `setuid` and verifies real/effective ids plus an empty supplementary set before `execve`. A root core with any isolation feature and no configured identity fails startup with an explicit diagnostic. The hello record is now 25 bytes `[role u8 | nonce 16 | uid u32 | gid u32]`, written by the child after the drop; the worker requires role/uid/gid agreement, a non-zero uid and exactly one record. The executable is frozen from `argv[0]`/`realpath` (absolute, regular, owner root/self, no group/world write) with no `$PATH` or `/proc` fallback. Descriptors: 3 channel, 4 inherited root, 5 hello, 0/1/2 `/dev/null`, >=6 closed; a role without a root closes fd 4, and stdio is pinned even for a directly invoked worker. `ForbidProcessCreation()` is a one-way process gate consulted by every spawn helper before the runtime pledge.
  - Files: `privsep/Credentials.{h,cpp}`, `privsep/Worker.{h,cpp}`, `privsep/RunWorker.cpp`, `libi2pd/Config.cpp`, `daemon/i2pd.cpp`, `tests/test-privsep-credentials.cpp`, extended `tests/test-privsep-worker-identity.cpp`.
  - Residual: the core itself is still not chrooted/dropped (workers only); an unprivileged core cannot clear supplementary groups, so such a deployment must start without them; NSS lookup happens before the sandbox by design; there is a narrowed stat/access-to-exec race on the frozen path.
- [ ] **[OPENBSD-SBX-10]** Identity-aware peer and root checks.
  - Priority P0 (root core with unprivileged workers); Status Implemented / static. The core-side storage clients accept a root core only when `privsep.user` is configured and compare the delegated root owner against the **worker** uid (not the core's euid). Workers accept a channel peer with their own uid or, when unprivileged, uid 0 (the delegating root core). `AdoptValidated` for a broker-forwarded worker socket uses `WorkerUid()`. The data directory must be owned by the configured worker identity.
  - Files: `privsep/{RouterStorage,DataStorage,TorrentStorage,LogWorker,Supervisor}.cpp`, `libi2pd_client/TorrentStorageWorker.cpp`, `privsep/Credentials.cpp`.
  - Residual: a root core plus `privsep.user` still requires the administrator to chown the data tree; a non-root core with supplementary groups fails closed at spawn.
- [x] **[OPENBSD-SBX-12]** Reject an all-slash unveil root and validate pledge text.
  - Priority P1; Status Implemented / static; Pending OpenBSD CI compilation; Pending CI tests. RT-026: `BuildOpenBSDPolicy` refused only relative/NUL paths, so `/`, `//` or `///` produced `unveil("/", "rwc")`; the builder and `ApplyOpenBSDPolicy` now refuse every all-slash root. `IsKnownPledgePromiseName()` is the single exported promise-table authority used by the builder, the file parser and the exhaustive role × unveil regression. Open: the `imsg_free` descriptor-ownership and `recvfd`-with-offered-control-buffer questions need a live OpenBSD run.
  - Files: `privsep/OpenBSDSandbox.{h,cpp}`, `tests/test-privsep-openbsd-policy.cpp`, `contrib/openbsd/i2pd.rc`.
- [ ] **[OPENBSD-SBX-11]** Generalize the pre-pledge broker to router/data storage and isolate named control sockets.
  - Priority P1; Status Pending. The broker currently spawns only torrent storage; router and data storage are spawned directly by the core in `init()` and cannot be replaced after the runtime pledge. Extend the broker with typed `SpawnStorageWorker`/`ConfigureSupervisedStorage`/`StorageSupervisorReply` messages (protocol v5), a role byte, per-role readiness and per-role config, so router/data clients adopt a broker channel and restart through it. Separately, the supervisor/storage `unix` removal is complete, but the TUI/I2PControl sockets still live under the datadir; move them out of any storage-unveiled root or prove `connect()` is denied, and add the negative test. Do not reintroduce `exec` in the core for this.
  - Reference: `privsep/Supervisor.cpp` broker, `privsep/RouterStorage.cpp`, `privsep/DataStorage.cpp`, `daemon/Daemon.cpp`, `privsep/Protocol.h`, `docs/security/privilege-separation.md`.

## Linux backend hardening continuation (2026-10-26, static)

Four read-only audits (storage worker, AF_UNIX/seqpacket IPC, credentials and
descriptors, supervision/namespaces) found two P0 defects: the Linux per-frame
`SCM_CREDENTIALS` check compared against `SO_PEERCRED` of the socket creator,
so every worker reply was rejected after a root core dropped the worker to
`privsep.user`; and the capability/bounding-set teardown ran inside the
already-unprivileged exec'ed worker, where `capset`/`PR_CAPBSET_DROP` return
EPERM and are silently tolerated. The storage seccomp filter also denied only
`socket`/`socketpair`, leaving `connect`/`execve`/`fork` reachable, and the
network namespace was a silent no-op. Everything below is Implemented / static,
Pending CI compilation and Pending CI tests.

- [ ] **[PRIVSEP-027]** Explicit per-frame peer expectation on Linux.
  - Priority P0 (isolation was functionally broken); Status Implemented / static. `Channel::PeerExpectation` carries uid/gid/pid with `requireGid`/`requirePid`/`allowRoot`; `CreatePair`, `Adopt`, `AdoptValidated` and every spawn helper install the topology-derived expectation. The core requires the direct child pid; a worker requires its own uid or uid 0 (root delegating core); an adopted broker socket requires the worker uid. A socket with a pre-queued record is rejected at adoption so a broker cannot pre-load an impersonating frame. The legacy `SO_PEERCRED` comparison remains only for raw transport tests (`configured=false`).
  - Files: `privsep/Channel.{h,cpp}`, `privsep/Worker.cpp`, tests `test-privsep-linux-ipc` (`TestPeerExpectation`, `TestAdoptRejectsPendingRecord`).
  - Residual: the worker->core direction is pid-bound but the core->worker direction is uid-only because the worker does not know the core pid; a same-uid sibling that already holds the worker channel can still inject. A second-uid regression requires a `sudo`/`doas` lane.
- [ ] **[PRIVSEP-028]** Capability teardown in the spawn child and post-exec verification.
  - Priority P0 (file capabilities survived into workers); Status Implemented / static. The forked child now sets `PR_SET_NO_NEW_PRIVS`, clears the ambient and bounding sets while still privileged, drops gid/uid, then calls `capset(0)` and verifies with `capget` before `execve`; the exec'ed worker re-asserts `PR_GET_NO_NEW_PRIVS == 1` and an empty capability set before reading a frame. Ignored signal dispositions are reset to `SIG_DFL` in the child.
  - Files: `privsep/LinuxSandbox.{h,cpp}`, `privsep/Worker.cpp`, `privsep/RunWorker.cpp`, tests `test-privsep-linux-sandbox` (`ExpectWorkerPrivileges`), `test-privsep-credentials` (now Unix, not OpenBSD-only).
  - Residual: a root container without `CAP_SETPCAP` fails closed at spawn; the core itself is still not dropped.
- [ ] **[PRIVSEP-029]** Linux storage confinement: connection lifecycle, exec/fork and read restrictions.
  - Priority P0/P1; Status Implemented / static. The `denyAll` seccomp branch denies `connect`, `bind`, `listen`, `accept`, `accept4`, `sendto`, `execve`, `execveat`, `fork`, `vfork`, `clone` and `clone3` in addition to `socket`/`socketpair`; Landlock handles `EXECUTE` without granting it through a writable root; the `Storage` profile sets `restrictFilesystemReads`; the socket/capability lockdown is installed **before** the configure frame and Landlock (which needs the delegated root) follows. An empty network namespace is attempted in the spawn child while it still has `CAP_SYS_ADMIN` (best-effort; seccomp remains the boundary).
  - Files: `privsep/LinuxSandbox.{h,cpp}`, `privsep/{RouterStorage,DataStorage,TorrentStorage,LogWorker}.cpp`, tests `test-privsep-linux-sandbox` (`exec`, `fork`, inherited `connect`, outside read, privileges).
  - Residual: cgroup-v2 limits, a global admission cap, a log-role deny-all socket profile for pre-opened sinks, and `UDP`-specific Landlock behavior remain open.
- [ ] **[PRIVSEP-030]** Executable identity and role/root pairing.
  - Priority P1; Status Implemented / static. The frozen executable is validated as a regular file owned by root/self, without group/world write, with a non-writable parent directory; its dev/inode/size are re-checked immediately before `execve` on Linux. Only `*-inherited` storage roles and the broker accept an inherited root; every other role refuses one, the root must be a directory owned by the worker uid without group/world write, and `RunWorker` closes fd 4 for any other role.
  - Files: `privsep/Worker.{h,cpp}`, `privsep/RunWorker.cpp`.
  - Residual: OpenBSD cannot re-`stat` after its x-only unveil/pledge, so a path replacement there relies on the frozen path and directory ownership; there is no `execveat(AT_EMPTY_PATH)` image binding yet.
- [ ] **[PRIVSEP-031]** Pending supervision/resource work.
  - Priority P1; Status Pending. Wire `ApplyLinuxCgroupV2Limits` per worker (parent-created cgroup, `clone3(CLONE_INTO_CGROUP)` or a start gate, `pids.max`/`memory.max`, `cgroup.kill` on stop); add a process-wide worker-admission cap; expose `SupervisorStatus` over the typed IPC; unify the three restart ladders and the stop budget; reap the broker on every loop turn; add a log-role deny-all socket profile for pre-opened sinks; and bind the worker's expected core pid once the hello carries it. No Linux runtime evidence exists.

## Windows multiprocess continuation (2026-10-26, static)

Four read-only audits (Named Pipes, local RPC/ALPC, tokens/AppContainer,
supervision/Job Objects) found that the transport primitives existed but had no
production consumer; spawn identity was on `argv` with no nonce; per-operation
authorization was dead code; the pipe was single-shot and a completed record
could be discarded on timeout; a restricted token without restricting SIDs was
the only confinement, so storage could use sockets and network could write
files; there was no supervisor/restart owner, no worker entry, and the service
could report STOPPED while the router still ran. Everything below is
Implemented / static, Pending CI compilation and Pending CI tests.

- [ ] **[WIN-006]** Windows worker entry and spawn-bound identity.
  - Priority P0; Status Implemented / static. `--privsep-worker <role> <pipe> <parentPid> <parentSession> <nonce>` is dispatched before `Daemon` and never initialises the router. The worker connects with `ConnectBound` to the spawned parent PID/session, sends a 32-byte CSPRNG nonce in the new `WorkerHello` (protocol v5) frame, and the server consumes it after impersonating the client and checking the user SID, PID/session, AppContainer SID and nonce. The role is bound only after the hello. The nonce is on the command line and is not a secret from a same-user process; the protected DACL and PID/session/container binding remain the primary boundary.
  - Files: `privsep/Protocol.h`, `privsep/WindowsIpc.{h,cpp}`, `daemon/i2pd.cpp`, `tests/test-privsep-windows-ipc.cpp`.
- [ ] **[WIN-007]** Per-operation authorization and authenticated transport.
  - Priority P0; Status Implemented / static. `WindowsChannel::SetRole` plus `Receive` enforce the shared registry after the role is bound: a role may only receive its request-direction types, any `Required*` descriptor type is refused (no descriptor channel), and a refusal is one typed `Error` under the 8-violation budget. `AcceptBound` rejects wrong PID/session/user/container/nonce and re-arms with a bounded backoff (16 per accept). The pipe is message-mode, `PIPE_REJECT_REMOTE_CLIENTS`, protected DACL with the service user, SYSTEM and the exact container SID, `FILE_FLAG_FIRST_PIPE_INSTANCE`, and a 64 KiB+1 receive buffer so oversize is terminal.
  - Files: `privsep/WindowsIpc.{h,cpp}`, tests `test-privsep-windows-ipc.cpp`.
  - Residual: the listener is still one instance per generation; a rejection is bounded but the pipe name is not session-scoped.
- [ ] **[WIN-008]** AppContainer/LPAC role isolation and delegated roots.
  - Priority P0 (network/filesystem separation); Status Implemented / static. `privsep/WindowsIsolation.cpp` is the single role authority: storage/log/crypto/admin are low-privilege AppContainers with no `internetClient`; network is an AppContainer with `internetClient`/`privateNetworkClientServer`; the supervisor uses a restricted token because it spawns children. Profiles are durable `openi2pd.<role>` and capability SIDs are derived; `GrantAppContainerPath` grants only the delegated write root to the container SID; no Everyone/ALL APPLICATION PACKAGES ACE is added. `SpawnWindowsWorker` uses `PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES` + the LPAC all-applications opt-out, refuses a container role without a container, a container for a non-container role, or a persistent-write role without a root, and never silently falls back to a restricted token. The table rejects any role with both an Internet capability and a write root.
  - Files: `privsep/WindowsIsolation.{h,cpp}`, `privsep/WindowsIpc.cpp`, `privsep/Capabilities.h`, `build/CMakeLists.txt`, `tests/test-privsep-windows-isolation.cpp`.
  - Residual: profiles are not deleted automatically; a network AppContainer can write its own profile folder; no live storage/network backend exists yet.
- [ ] **[WIN-009]** Spawn, Job Object and mitigation hardening.
  - Priority P1; Status Implemented / static. The child is created suspended with `CREATE_NO_WINDOW`, `EXTENDED_STARTUPINFO_PRESENT`, `bInheritHandles=FALSE`, NUL std handles, an explicit empty handle list and a computed attribute count; `PROC_THREAD_ATTRIBUTE_JOB_LIST` is used with an `AssignProcessToJobObject` fallback while suspended; every failure terminates the job/process and waits; `TerminateAndWait`/`Stop` terminate the Job Object; per-role memory/process limits and CFG/dynamic-code/extension-point/strict-handle/child-process mitigation bits are applied with SDK guards.
  - Files: `privsep/WindowsIpc.{h,cpp}`.
  - Residual: nested-job topology can still reject assignment; the diagnostic is reported; a restrictive parent job needs an operator change.
- [ ] **[WIN-010]** Windows worker supervisor and recovery.
  - Priority P0; Status Implemented / static. `WindowsWorkerSupervisor` owns one role, creates the per-generation pipe and AppContainer identity, spawns and authenticates the child with the PID/session/role/nonce/container binding, publishes `Starting/Ready/Restarting/Failed` through the shared `SupervisorStatus`, restarts under the shared 250 ms→30 s / 8-in-60 s budget with a monotonic generation, and stops with a bounded `Shutdown`→grace→`TerminateJobObject` sequence. Setup failures are terminal and handle-neutral; `KILL_ON_JOB_CLOSE` is the backstop.
  - Files: `privsep/WindowsSupervisor.{h,cpp}`, `tests/test-privsep-windows-supervisor.cpp`, `Win32/Win32Service.cpp`.
  - Residual: no daemon path instantiates it yet; live storage/network role backends do not exist. Static review also found `Start()` outside the mutex shared by stop/monitor operations, an unenforced single-start precondition, a raw `Channel()` pointer that can be invalidated during stop/restart, and unsynchronized public getters for mutable policy/worker state. Define lifecycle serialization and owned/snapshot getter contracts before daemon wiring; add concurrency regressions.
- [ ] **[WIN-011]** Service stop/shutdown recovery.
  - Priority P1; Status Implemented / static. `SERVICE_START/STOP_PENDING` use non-zero wait hints, `Start` failure unwinds `Daemon.start()` and reports a real service code, `OnShutdown` drains `Daemon.stop()` within a bounded budget instead of reporting STOPPED while the router runs, `ServiceMain` no longer throws across the SCM callback, and the stop flag is published atomically.
  - Files: `Win32/Win32Service.cpp`.
  - Residual: no live SCM/service-account test exists.
- [ ] **[WIN-012]** Local RPC decision.
  - Priority P2; Status Dropped (ncalrpc not selected; named pipes retained). Message-mode Named Pipes are retained. `ncalrpc` would add per-call SSPI identity but requires `rpcrt4`/MIDL or checked-in stubs, a second core-hosted interface for worker→core frames (`Pong`/`Error`/supervisor replies), a separate cancellation model, and a `MaxRpcSize` clamp; it does not solve name squatting better than `FILE_FLAG_FIRST_PIPE_INSTANCE` plus a random name. Revisit only for a real cross-principal/AppContainer administrative split, and then migrate the control plane only. No undocumented ALPC (`NtCreatePort`/`NtConnectPort`/`NtRequestWaitReplyPort`, `\RPC Control\`, raw `ntdll` exports) is used anywhere.
  - Files: `docs/security/windows-worker-ipc.md`.
- [ ] **[WIN-013]** Production wiring and role backends.
  - Priority P1; Status Pending. Start `WindowsWorkerSupervisor` from the daemon/service for the log (and then storage/network) roles, pass the delegated root, surface the supervisor status in the TUI/Android admin path, and implement the actual Windows log/storage/network role loops. Until then no Windows worker is started by production.

## Android multiprocess and lifecycle continuation (2026-10-26, static)

Four read-only audits (services/lifecycle, Binder/AIDL, JNI, SAF/storage) found
that the router service was Activity-independent but a graceful stop could be
lost on process death; the SAF broker trusted same-UID as its whole
authorization model and exposed an unscoped export truncate plus a generationless
`retire()`; the JNI string path passed `nullptr` to `NewString` for empty
results and could leave a pending exception; `stopDaemon` could not cancel an
in-flight start; and nothing prevented a second router from starting inside the
storage broker process. Everything below is Implemented / static, Pending CI
compilation and Pending CI tests.

- [ ] **[ANDROID-023]** Durable run intent and task removal.
  - Priority P0 (Activity/process independence); Status Implemented / static. `RouterRunState` persists `run_phase`/`graceful_deadline_epoch_ms`/`run_generation` in the existing `router_state` preferences, mirrors the legacy `should_run` boolean, and is reconciled in `onCreate`/`Restore`: an expired drain is terminal (no resurrection on `START_STICKY`/boot), a live drain re-arms the remaining wall-clock deadline only after `startedOkay`, and corrupt/absurd deadlines are clamped or fail closed. `onTaskRemoved` keeps the daemon (manifest `stopWithTask=false`), republishes the notification and records bounded diagnostics; `onDestroy` purges all pending main-handler callbacks; the notification channel is verified inside `ensureForeground()` and restore failure publishes `restoreDeferred` with one bounded retry.
  - Files: `RouterService.java`, new `RouterRunState.java`, `src/test/.../RouterRunStateTest.java`; `control-security-static` pins the persisted keys, `onTaskRemoved`, the callback purge and `stopWithTask="false"`.
  - Residual: wall-clock jumps, asynchronous `apply()`, OEM force-stop, and a `MY_PACKAGE_REPLACED` during a drain are outside the service's control; no device run.
- [ ] **[ANDROID-024]** SAF broker authorization, admission and recovery (AIDL v3).
  - Priority P0 (capability boundary); Status Implemented / static. AIDL v3 provides `handshake()`/`apiVersion()`, a one-shot `prepareExport` token consumed by `openExport(token)`, `retire(generation)`, `deleteByRelative` and `removeEmptyDirectory`. Every root, handle, operation and token is bound to the exact `(uid,pid)` that created it; `cancel` is owner-scoped; `closeFile`/`revokeTree` require the owner; `retire` requires the active control endpoint and broker generation. Admission returns typed `0/false/null` instead of throwing. The watchdog cancels the provider at 15 s and kills the broker only at 30 s if the same operation is still registered, so one slow read does not drop every torrent handle. The watchdog is armed only after `ioLock`, so a queued operation is not fenced for a stalled sibling; the client bind budget recovers from a transient broker crash (6 attempts, 250 ms→10 s, attempts restored only after a 30 s stable binding) without an application restart. The client performs a bounded handshake/API-version check, uses the export token, holds the retiring authority fence until Binder death, and distinguishes `BUSY`/`TIMEOUT`/`UNAVAILABLE` from authoritative failure; no `ParcelFileDescriptor` crosses Binder.
  - Files: `ITorrentSafStorage.aidl`, `TorrentSafStorageService.java`, `TorrentSafStorage.java`, `src/test/.../TorrentSafProtocolTest.java`, `androidTest/.../TorrentSafBrokerContractTest.java`, fixed `TorrentSafCancellationWireTest`; `control-security-static` pins AIDL v3, `(uid,pid)` binding, the two-stage watchdog and the no-descriptor-over-Binder rule.
  - Residual: same-UID remains the hard boundary (foreign-UID denial needs a helper APK); a provider blocking >30 s still fences the broker; a user-chosen single-document export that fails is left zero-length (deleting the user's document would be destructive); native `Busy` retry semantics are caller-driven.
- [ ] **[ANDROID-025]** JNI process role, string boundary and stop cancellation.
  - Priority P0/P1; Status Implemented / static. A one-shot process role (`Router`/`StorageBroker`) is claimed in native memory; `startDaemon`/SAF bridge require `Router`, `restrictSafStorageProcess` claims `StorageBroker`, and a conflict returns a fixed token without starting a router. `NewStringChecked` never passes a null `jchar*` for empty results; `Utf8FromJavaString` clears a pending exception; `buildTorrentMetadata` uses `ScopedLocalRef` and clears exceptions on every failure. `stopDaemon` publishes a native stop token before any monitor, `DaemonAndroid::Start` checks it in the asset loop and around init/start, and returns `start-canceled`; the Java start maps it to stopped with at most one rollback stop. SAF bridge/payload destruction no longer calls JNI from static/stop contexts; payloads are detached on the stop path; `getTransitTunnelsCount` handles `LinkageError`.
  - Files: `i2pd_android.cpp`, `DaemonAndroid.{h,cpp}`, `DaemonWrapper.java`, `I2PD_JNI.java`, `tests/test-android-daemon-lifecycle.cpp`, `control-security-static` pins.
  - Residual: the role guard is process-memory only and does not defend against a compromised process; a payload destroyed on an unattached worker thread leaves its document to the broker/process end; no CheckJNI/device evidence.
- [ ] **[ANDROID-026]** Router/presentation process split and topology.
  - Priority P1; Status Pending. Storage already runs in `:torrent_storage` (same UID; a real heap/crash/seccomp boundary, not a privilege boundary). Networking cannot be split into a separate permission domain: Android grants `INTERNET` per UID and an `isolatedProcess` loses both INTERNET and persisted SAF grants. The remaining split is router vs presentation: move `RouterService`, `DaemonWrapper`, JNI and the SAF client to `:i2pd_router`, add a closed `IRouterControl` AIDL (`RouterSnapshot`/`LogEntry` Parcelable, typed admin verbs), replace `RouterService.isRouterRunning()` for the tile/boot paths, and keep the Activity/ViewModel in the default process. Do not claim this split until the AIDL migration is compiled and device-tested.
  - Reference: `RouterRepository.java`, `RouterService.java`, `I2PdQSTileService.java`, `AndroidManifest.xml`.
- [ ] **[ANDROID-027]** Java 25 build/D8/R8/ART evidence gates.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. The Java 25 probe now dexes every nested record/sealed class (not only the outer class), requires DEX **039** at `--min-api 29`, and keeps a historical DEX 037 transcript only as provenance. `check-config.sh` rejects any older Java release (8/11/17/21/23/24), pins `android.builtInKotlin=false`, checks `--min-api 29` parity, and bans API-30+/33+ collection/String/stream/virtual-thread APIs in app and instrumentation source (unit tests on the build JDK are exempt). The Android job now asserts DEX 039 and the absence of `java/lang/Record`, `ObjectMethods`, `SwitchBootstraps` and `MatchException` in the packaged debug DEX, and runs the JNI symbol parity check. Run 40504357198 (SHA `cec24388`) showed that unit tests/Lint did not resolve AGP's R8 artifact before the probe; the workflow now runs the existing APK build before the R8 cache lookup. R8 keep rules cover the JNI-looked-up `TorrentSafStorage` class and the SAF broker/AIDL names, although minification remains disabled.
  - Files: `android/tools/java25-probe/{verify-java25.sh,check-config.sh}`, `.github/workflows/build.yml`, `android/app/proguard-project.txt`, `docs/android-java25.md`, `android/tools/check-android-jni-symbols.pl`.
  - Residual: corrected AGP-selected D8/R8 ordering is Pending CI validation; Lint major-69, API-37 platform resolution, device/API-29 execution and R8-minified behaviour remain manual-CI/device work.
- [ ] **[ANDROID-028]** JNI references, ownership and lifecycle corrections.
  - Priority P0; Status Implemented / static. The three `noexcept` definitions now match the checked-in header; the UTF-16 buffer uses an RAII owner so `ReleaseStringChars` runs even on allocation failure; `setDataDir`/`setRuntimeLogLevel` bound the inbound string before conversion; `NewByteArray` failure clears its pending OOM; the SAF bridge reuses one process-lifetime global class reference instead of leaking one per daemon restart (a class-identity change retains the old bridge for its payloads); `SafEnv.failed` is checked before every provider call; the dead `DaemonAndroidImpl::restart()` bypass was removed; and a compile-free Java↔header↔C++ symbol parity check runs in the Android job.
  - Files: `i2pd_android.cpp`, `DaemonAndroid.{h,cpp}`, `dev_uhden_i2pd_router_I2PD_JNI.h`, `android/tools/check-android-jni-symbols.pl`, `.github/workflows/build.yml`, `docs/android-jni-status.md`.
  - Residual: per-call SAF thread attach/detach, transient provider failures still invalidate pieces, stop-path detach latency under a blocked provider, and CheckJNI/device evidence remain open.
- [ ] **[ANDROID-029]** Java 25 code modernization and lifecycle cleanup.
  - Priority P1; Status Implemented / static. `RuntimeAdminPolicy` now returns a typed `ReseedStatus` record (with an explicit `UNKNOWN`) instead of a seven-position `List<String>`; `DaemonWrapper.State.isStartedOkay()` is an exhaustive pattern switch; the `LogLevel` spacing defect is fixed; and the docs no longer claim streams/collectors are used. The existing sealed `RouterCommand` hierarchy and exhaustive service dispatch remain the reference pattern. `TorrentSafStorage`/fragments still perform some main-thread preference/URI work, which is tracked as a residual rather than silently moved.
  - Files: `RuntimeAdminPolicy.java`, `RuntimeAdminFragment.java`, `RuntimeAdminPolicyTest.java`, `DaemonWrapper.java`, `LogLevel.java`, `docs/android-modernization.md`.
  - Residual: main-thread SAF grant persistence, a generic typed admin reply/handoff facade, and owner-scoped result sinks remain follow-ups; no Kotlin/Compose or Java-level reduction.
- [ ] **[ANDROID-030]** Native GUI Material 3, accessibility and tablet completion.
  - Priority P1; Status Implemented / static. `UiFactory` now owns the shared programmatic-screen contract: 48dp minimum touch target, logical padding, a centred `MaxWidthLinearLayout` column (840dp, 1000dp at `w600dp`) and a single-utterance content/state description. Torrents, address book and runtime administration use it. `TorrentRow` is a bounded record decoder for `TORRENTS` (rejects a non-numeric id, drops a malformed hash/magnet, clamps counters/percent, caps text), the actions dialog is titled with the torrent name, and the private/error text joins the TalkBack description. Address rows announce name/destination/blinded; the hard-coded `(blinded)` string is now `address_book_blinded` in all four catalogs. The graceful-stop countdown is no longer a live region. The foreground notification offers Graceful stop or Cancel graceful stop according to the drain state with `setOnlyAlertOnce`. Secondary destinations are hidden while a detail is open and every fragment tag is hidden on destination change. Selecting or detaching a SAF payload tree runs on the service SAF worker with a typed main-thread result instead of `SharedPreferences.commit()` plus provider calls in the picker callback; the torrent session/SAF selection is restored from instance state.
  - Files: `UiFactory.java`, `TorrentRow.java`, `TorrentsFragment.java`, `AddressBookFragment.java`, `RuntimeAdminFragment.java`, `RouterService.java`, `RouterRepository.java`, `RouterViewModel.java`, `MainActivity.java`, `fragment_tunnels.xml`, `values*/strings.xml`, `values-sw600dp/dimens.xml`, `UiContractTest.java`, new `TorrentRowTest.java`.
  - Residual: per-tunnel inventory/accept-transit control, config search/editor beyond the validated subset, two-pane tablet detail layouts, notification live counters, ViewModel-owned traffic history, and no device/TalkBack/visual evidence.
- [ ] **[ANDROID-031]** Manual API 29 emulator UI/accessibility lane.
  - Priority P1; Status Validated by CI on historical release run `51190994599` (`ebc9f39c1`); current audit worktree Pending API 29/device CI. `.github/workflows/build-android.yml` provides the opt-in `android_ui` dispatch input and `android-ui` job (x86_64 vcpkg API 29, emulator/AVD setup, `connectedDebugAndroidTest`, report/assertion/logcat upload). The default `79cf34a95` dispatch skipped UI/signing.
  - Files: `.github/workflows/build-android.yml`, `android/app/src/androidTest/**`.
  - Residual: current Dec 24 changes, x86_64 emulator boot/KVM variability, TalkBack/visual checks, current-API lane and SAF real-provider fault injection remain pending device evidence.

## Documentation and identity consolidation (2026-10-26, static)

- [x] **[DOCS-012]** Consolidate the Markdown technical guides and navigation.
  - Priority P1; Status Implemented / static; Pending manual docs CI. IPC pages now state protocol v5, the per-type registry ceilings, `WorkerHello`/`ConfigureTorrentStorageSupervised`, cancellation/generation fencing, the correct TUI timeouts and the complete torrent verb table. C++23 documents build probes, `i2p::expected` and the `Transports` jthread remainder. The JNI page is marked as a historical snapshot with the 43-symbol checker as authority. OpenBSD `pledge_file` is documented as a fail-closed subset selector. Build-system components, uninstall guidance, Debian docs install and RPM desktop/icon parity are corrected. Cross-links connect IPC, torrent, Android, OpenBSD, packaging and security. Heading structure is fixed in `devs/i2pd-specifics.md`, `tutorials/blinded-addresse.md` and the FAQ.
  - Files: `docs/{security/ipc-protocol.md,tui-ipc.md,torrent/ipc.md,cpp23-migration.md,android-jni-status.md,security/process-capabilities.md,security/openbsd-validation.md,build-system.md,architecture.md,ci.md}`, `contrib/openbsd/README.md`, `debian/{rules,i2pd.install}`, `contrib/rpm/*.spec`.
- [x] **[LEGAL-003]** Add the NOTICE inventory and legal-metadata contract.
  - Priority P0; Status Implemented / static; Pending packaging CI. The initial `NOTICE` audit recorded the project, imported docs, then-CC-marked docs, tools, artwork, Android and bundled-component licences; CMake, Debian and both RPM specs install it. `Win32/Resource.rc2` restores the PurpleI2P + fork `LegalCopyright`; root/Android licenses gain SPDX lines; the then-current AGENTS and docs described the mixed BSD/CC scope. LEGAL-003 supersedes that license split. New `tests/check-legal-metadata.cmake` pins holders, SPDX, NOTICE and install parity.
  - Files: `NOTICE`, `LICENSE`, `android/LICENSE`, `Win32/Resource.rc2`, `build/CMakeLists.txt`, `debian/*`, `contrib/rpm/*`, `docs/about/license.md`, `docs/file-headers.md`, `docs/attribution-audit.md`, `tests/check-legal-metadata.cmake`.
- [x] **[I18N-010]** Publish the four-language policy and pin it.
  - Priority P1; Status Implemented / static; Pending CI. `docs/i18n.md` is the single policy for native `en/es/ru/zh-Hans`, Android `en/es/ru/zh-CN`, English/`zh-TW` fallback, plural arity, translated surface and identifiers; README, docs index and configuration link it. `check-i18n.cmake` pins the tags and links; stale "built-in web/proxy" wording is removed.
  - Files: `docs/i18n.md`, `docs/mkdocs.yml`, `README.md`, `docs/index.md`, `docs/user-guide/configuration.md`, `contrib/i2pd.conf`, `tests/check-i18n.cmake`.
- [x] **[BRAND-013]** Reconcile branding provenance and package visuals.
  - Priority P2; Status Implemented / static; Pending package/device/visual CI. The canonical/mirrored palette gains the full contrast table; `docs/branding/assets.md` stops claiming a separate packaging master; `docs/REBRANDING.md` records `open-i2pd` as a frozen technical spelling; RPM ships the desktop file and hicolor icons like Debian.
  - Files: `assets/branding/colors.md`, `docs/assets/branding/colors.md`, `docs/branding/assets.md`, `docs/REBRANDING.md`, `contrib/rpm/*.spec`.

## Service-definition consolidation (2026-10-26, static)

- [x] **[SERVICE-007]** Harden the packaged systemd unit.
  - Priority P0; Status Implemented / static; Pending CI tests. `LogsDirectory=i2pd`/`LogsDirectoryMode=0700` makes the documented `log = file` opt-in writable under `ProtectSystem=strict`; `KillMode=mixed` is documented as the main-process-only stop signal with cgroup `SIGKILL` only at the deadline; `SyslogIdentifier=open-i2pd` is recorded as a frozen journal-filter identifier. `ExecReload`, `TimeoutStopSec=660`, `Restart=on-failure`, start limits, `UMask=0077`, `LimitNOFILE=8192` and the hardening set are pinned by `check-services`.
  - Files: `contrib/i2pd.service` (with `debian/i2pd.service` symlink), `contrib/tmpfiles.d/i2pd.conf`, `tests/check-services.cmake`.
- [x] **[SERVICE-008]** Reconcile OpenRC, runit, s6/s6-rc, dinit and Upstart.
  - Priority P1; Status Implemented / static; Pending CI tests. OpenRC gains `respawn_period=300`, `rc_ulimit="-n 8192"`, checked `checkpath` calls, required tunnel config/dir and a correct `SIGINT/660` retry form with option-before-name `supervise-daemon` calls. runit gains a bounded `chpst -o 8192`, account/config preconditions, a five-second `finish` and a `log/config` rotation policy; no `down-signal` is shipped because runsv has no per-service timeout. s6/s6-rc gain `s6-softlimit -o 8192`, `finish` and `timeout-finish 10000`, with argv parity enforced. dinit/Upstart sample comments and `console log` are corrected.
  - Files: `contrib/openrc/*`, `contrib/runit/*`, `contrib/s6/*`, `contrib/s6-rc/*`, `contrib/dinit/i2pd`, `contrib/upstart/i2pd.upstart`, `build/CMakeLists.txt`.
- [x] **[SERVICE-009]** Make the SysVinit stop/reload contract robust.
  - Priority P1; Status Implemented / static; Pending CI tests. `force-reload` is now a real stop/start (LSB), `reload` remains `SIGHUP`; the PID is compared with `/proc/<pid>/exe` (stripping ` (deleted)`) before signalling; `stop` re-checks `is_running` after `--oknodo`; `DAEMON_OPTS` splitting disables pathname expansion; `Should-Start: $syslog`, minimal LSB `log_*` fallbacks and `yes|true|1` enablement are added.
  - Files: `contrib/sysvinit/i2pd`, `debian/i2pd.init` symlink, `contrib/sysvinit/README.md`.
- [x] **[SERVICE-010]** Correct Shepherd and OpenBSD stop semantics and the port template.
  - Priority P1; Status Implemented / static; Pending CI tests. Shepherd uses a 660-second grace period and documents its process-group signal. OpenBSD rc.d adds `rc_stop_signal=INT` and `daemon_execdir`, so `rcctl stop` reaches the drain under `daemon_timeout=660`; `rc_bg=YES` is documented as non-readiness. The port installs mirrored `share/examples/etc/...` and `share/examples/var/i2pd`, drops dead certificate samples, keeps config root-owned, creates `/var/i2pd` 0700 and ships `LICENSE`/`NOTICE`/tools licence; DESCR stops claiming unbuilt tools.
  - Files: `contrib/shepherd/i2pd.scm`, `contrib/openbsd/{i2pd.rc,README.md,port/*}`, `docs/security/openbsd-validation.md`.
- [x] **[SERVICE-011]** Preserve crash and exception exit semantics.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. `SIGABRT` is removed from the blocked/dispatched set so an abort keeps its default disposition instead of becoming an orderly exit 0; an exception escaping `init`/`start`/`run`/`stop` is caught in `main`, logged as a non-secret fatal error and returns `EXIT_FAILURE`.
  - Files: `daemon/UnixDaemon.cpp`, `daemon/i2pd.cpp`, `docs/user-guide/run.md`.
- [x] **[SERVICE-012]** Extend the compile-free service contract and manual install matrix.
  - Priority P0; Status Implemented / static; Pending CI tests. `tests/check-services.cmake` now asserts every unit/script token (signals, budgets, users, paths, modes, retry forms, finish/backoff, log policy, exact `down-signal`/`timeout-kill`/`timeout-finish` values), s6/s6-rc argv equality, the `base` dependency marker, Debian/contrib identity, the manager matrix and the documentation caveats. `tests/check-build-system.cmake` and `check-packaging.cmake` pin the new installed files and port samples. The manual packaging workflow gains `service-install-matrix`, which configures each manager, installs only the `Service` component and rejects the dinit/Upstart samples; `build.yml` runs `check-services`.
  - Files: `tests/check-services.cmake`, `tests/check-build-system.cmake`, `tests/check-packaging.cmake`, `.github/workflows/{build,packaging}.yml`, `docs/service-management.md`.
- [ ] **[SERVICE-013]** Remaining service-side validation and policy.
  - Priority P2; Status Pending. No manager start/stop, `systemd-analyze verify`, `rcctl`, `s6-rc-compile`, `herd`, `pkg_create` or device/VM run exists for the current tree. Open decisions: Windows service registration, RPM upgrade-restart policy, Shepherd respawn-rate limiting (no built-in burst limit), an s6 syslog dependency/pipeline, dinit log rotation, hardening additions (`PrivateDevices`, `SystemCallFilter`, `ProtectProc`) only with CI evidence, and a genuine OpenBSD port/`pkg_add` lane.

## Packaging consolidation (2026-10-26, static)

- [x] **[PKG-020]** Align CMake component payload with every packager.
  - Priority P0; Status Implemented / static; Pending CI tests. `Documentation` installs `ChangeLog`, `LICENSE`, `NOTICE`, `README.md`, `LICENSE.i2pd-tools` (renamed) and the filtered docs/branding trees. The standalone CC-BY-SA notice and imported-docs `LICENSE.i2pd-docs-en` file have been removed repository-wide; all project documentation is BSD-3-Clause under LEGAL-003. Man pages moved to `Runtime`/`Tui`/`Tools` so `I2PD_INSTALL_DOCS=OFF` no longer drops them. A service manager combined with `I2PD_INSTALL_CONFIG=OFF` is rejected at configure time.
  - Files: `build/CMakeLists.txt`, `tools/CMakeLists.txt`, `tests/check-build-system.cmake`.
- [x] **[PKG-021]** Correct the Debian manifests, rules and control metadata.
  - Priority P0; Status Implemented / static; Pending CI tests. `i2pd.install` claims the actual `debian/tmp` docs, branding and man pages, plus the tools licence instead of the unfiltered source trees; `i2pd-tui.install` owns its man page and the duplicate source-tree copies were removed. `rules` pins `I2PD_INSTALL_CONFIG=ON`, `I2PD_OPENSSL_EXPECT=OpenSSL`, honors `DEB_BUILD_OPTIONS=parallel=N` and runs `dh_apparmor`; `control` adds `dh-apparmor`, `dh-sequence-installsysusers` and the `Breaks`/`Replaces` split.
  - Files: `debian/{control,rules,i2pd.install,i2pd-tui.install}`, removed `debian/i2pd.1`/`i2pd-tui.manpages`.
- [x] **[PKG-022]** Make upgrades preserve data and avoid root-owned state.
  - Priority P0; Status Implemented / static; Pending CI tests. New `debian/i2pd.preinst` moves a real `/var/lib/i2pd/certificates` directory to `.dpkg-old` before the symlink is unpacked. `postinst` repairs only a root-owned, otherwise empty state/log/runtime directory and a root-owned log file; administrator modes are untouched. The static Debian package drops the removed config/tunnel links and gains the same repair logic.
  - Files: `debian/{i2pd.preinst,postinst}`, `contrib/static/debian/{i2pd.links,i2pd.postinst}`, `debian/NEWS`, `debian/changelog`.
- [x] **[PKG-023]** Load and scope the AppArmor profile.
  - Priority P1; Status Implemented / static; Pending CI tests. The profile gains `flags=(attach_disconnected)`, `mixr` for the worker re-exec, `/var/lib/i2pd/** rwk`, log-directory access and `/run/i2pd/*.sock`; `dh_apparmor` loads/reloads it and the Debian test parses it with `apparmor_parser -Q`. The sysusers policy is installed through `dh_installsysusers`.
  - Files: `contrib/apparmor/usr.bin.i2pd`, `debian/i2pd.apparmor` (removed), `debian/i2pd.sysusers`, `debian/tests/smoke`.
- [x] **[PKG-024]** Modernize the OpenBSD port layout.
  - Priority P1; Status Implemented / static; Pending CI tests. `SEPARATE_BUILD` with `WRKBUILD=${WRKDIST}/obj`, `-DI2PD_OPENSSL_EXPECT=LibreSSL`, CMake-owned man pages, `share/examples/var/i2pd/subscriptions.txt`, `@newuser` login class `i2pd`, `pexp` in rc.d, `daemon_execdir` comment, root-owned configuration and `/var/i2pd` 0700. The port packages preserved license metadata and its READMEs document `doas -u _i2pd i2pd-tui`.
  - Files: `contrib/openbsd/{i2pd.rc,i2pd.conf,README.md,port/*}`.
- [x] **[PKG-025]** Synchronize RPM, static and container resources.
  - Priority P1; Status Implemented / static; Pending CI tests. Both RPM specs rename `LICENSE`/`README` from tools instead of colliding under `%doc`, and list the desktop/icons in the release spec. The static Debian manifest gains `LICENSE` and the CMake man page; the container image ships `LICENSE`/`NOTICE` and no longer fails on a persisted certificate link. Standalone CC-BY-SA notice installation has been removed from all package formats.
  - Files: `contrib/rpm/*.spec`, `contrib/static/i2pd.spec`, `contrib/static/debian/*`, `contrib/docker/*`.
- [x] **[PKG-026]** Extend the packaging contracts.
  - Priority P0; Status Implemented / static; Pending CI tests. `check-packaging` pins the CMake→manifest paths, rules flags, `Breaks`/`Replaces`, preinst migration, sysusers, AppArmor rules, autopkgtest coverage, DEP-5 stanzas, OpenBSD build variables and RPM `%files`. `check-legal-metadata` pins the CMake tools licence rename, absence of standalone CC-BY-SA notice files, static docs and RPM notices. The packaging workflow validates the profile/desktop entry, docs/man payload, tmpfiles modes and split.
  - Files: `tests/check-{packaging,legal-metadata}.cmake`, `.github/workflows/{build,packaging}.yml`, `debian/tests/{control,smoke}`.
- [ ] **[PKG-027]** Remaining packaging validation and decisions.
  - Priority P2; Status Partially implemented / static; Pending CI tests. The historical smoke assertion for compressed `/usr/share/doc/i2pd/changelog.gz` is corrected in `debian/tests/smoke` and `check-packaging`. The Lintian `duplicate-updaterc.d-calls-in-postrm` was traced to the static package's explicit `update-rc.d` call plus `dh_installinit`'s generated action; the explicit call was removed, leaving the static postrm delegate cleanup at `#DEBHELPER#`. Open items remain: decide whether to split `i2pd-tools` from the Debian daemon package, validate AppArmor on an enforcing kernel, add OpenBSD port build and Fedora/static package execution lanes, and re-run Debian lifecycle/RPM/static/OpenBSD checks on the corrected revision. No local package build, lintian, autopkgtest, container runtime, `pkg_create`/`pkg_add` or service run occurred.

## Test integration and manual CI (2026-10-26, static)

- [x] **[TEST-024]** Give every CTest target a label, timeout and parallel-safety contract.
  - Priority P0; Status Implemented / static; Pending CI tests. `i2pd_add_test()` sets 120 s normally and 300 s under any sanitizer; forked sandbox/credential/storage-worker tests are `RUN_SERIAL`; the fixed-`/tmp` tests share `openi2pd-fixed-tmp`. Label gaps for `privsep`/TUI IPC, tunnel restart/replay, torrent DHT/PEX/scheduler and documentation/i18n tests are corrected, and compile-free checks carry `ci`.
  - Files: `tests/CMakeLists.txt`.
- [x] **[TEST-025]** Restore assert coverage and timeout bounds in tools/fuzz targets.
  - Priority P0; Status Implemented / static; Pending CI tests. `test-tools-getopt` and the libFuzzer harnesses receive `-UNDEBUG`; the opt-in Perl tests no longer inherit the 1500 s default; the Windows AF_UNIX control-socket stub returns 77 with `SKIP_RETURN_CODE`; fuzz smoke entries use the 25 s/30 s budget.
  - Files: `tools/CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/test-i2pcontrol-socket.cpp`.
- [x] **[TEST-026]** Add a reproducible provider-independent X25519 known-answer regression.
  - Priority P1; Status Implemented / static; Pending CI compilation/tests. `test-x25519-rfc7748` pins RFC 7748 section 6.1 public keys and shared secret through the production `X25519Keys` API, with labels `i2p;security;unit`.
  - Files: `tests/test-x25519-rfc7748.cpp`, `tests/CMakeLists.txt`, `docs/testing.md`.
- [x] **[TEST-027]** Make CTest selection and evidence fail closed in every workflow.
  - Priority P0; Status Implemented / static; Pending CI tests. Executing `ctest` calls use `--no-tests=error`, `--output-junit`, and `-j 2` (release/platform) or `-j 1` (sanitizers); JUnit/`Testing` artifacts are uploaded. Linux/sanitizer builds require Perl. The Windows MSVC lane builds/runs both privsep Windows targets, and OpenBSD archives `configure.log`.
  - Files: `.github/workflows/{build,build-windows,build-openbsd,fuzz}.yml`.
- [x] **[TEST-028]** Fix failure-hiding/false-pass shell pipelines in the Android lane.
  - Priority P1; Status Implemented / static; Pending CI tests. `javap` and DEX `strings` checks write to temporary files before `grep`, removing SIGPIPE false failures/passes; the unbounded `adb wait-for-device` has a 180 s timeout; the duplicated optional `perlcritic` block is removed from the Linux job.
  - Files: `.github/workflows/build.yml`.
- [x] **[TEST-029]** Guard manual-only workflows and empty CTest selections statically.
  - Priority P0; Status Implemented / static; Pending CI tests. New `tools/scripts/check-workflows.pl` rejects triggers other than `workflow_dispatch`/`workflow_call`, `continue-on-error`, and executing ctest lines without `--no-tests=error`/`--output-junit`; it runs as CTest `workflow-static` and in `skills-static`, and the fuzzer list must appear in `docs/testing.md`.
  - Files: `tools/scripts/check-workflows.pl`, `tests/CMakeLists.txt`, `tools/CMakeLists.txt`, `tools/tests/perl-portability.t`, `tests/check-build-system.cmake`, `.github/workflows/build.yml`, `docs/{ci,testing}.md`.
- [x] **[TEST-030]** Document the real labels, budgets and fuzzer inventory.
  - Priority P2; Status Implemented / static. `docs/testing.md` now lists `cli`/`integration`/`workflow`/`reference`/`critic`/`binary`, the `RUN_SERIAL`/resource-lock policy, all fifteen fuzzers and the RFC 7748 KAT; `docs/ci.md` documents the workflow guard, `-j`, JUnit, `--no-tests=error` and the corrected `perl_style` input name.
  - Files: `docs/testing.md`, `docs/ci.md`.
- [ ] **[TEST-031]** Remaining coverage and dynamic validation.
  - Priority P2; Status Pending. No configure/build/CTest/sanitizer/fuzzer/workflow dispatch exists for this tree. High-value open regressions: SSU2 long-header/AEAD/clock-skew, NTCP2 data-block ordering, tunnel layer/build-time windows, valid signed SU3, ECIES DateTime window, netDb freshness/clock injection, privsep violation budget/cancellation/router-storage restart, torrent tracker deadline/DHT purge/remove-all, and Android JNI/SAF device tests. Fuzzer library instrumentation and dedicated NTCP2/SSU2 harnesses also remain open.

## Security fuzzing and negative coverage (2026-10-26, static)

- [x] **[TEST-032]** Make fuzzing reproducible with checked-in corpora and per-target bounds.
  - Priority P0; Status Implemented / static; Pending CI tests. `tests/fuzz/corpus/<target>/` holds one small non-secret seed per target (15 targets, ≤64 KiB each); CMake smoke entries pass the seed directory, a per-target `-max_len` and a per-target artifact directory. `check-build-system.cmake` rejects orphan/empty corpora, oversized seeds, credential-like names, a missing corpus and a fuzzer listed only once in `fuzz.yml`.
  - Files: `tests/fuzz/corpus/**`, `tests/CMakeLists.txt`, `tests/check-build-system.cmake`.
- [x] **[TEST-033]** Add NTCP2, SAM, I2CP and I2NP database fuzz harnesses.
  - Priority P1; Status Implemented / static; Pending CI tests. New `fuzz-ntcp2-blocks` (SessionConfirmed/padding), `fuzz-sam-control` (HELLO/params/frame), `fuzz-i2cp-message` (SEND parser) and `fuzz-i2np-database` (DatabaseSearchReply) run under the existing ASan+UBSan fuzzer flags with `-fno-sanitize-recover=all`.
  - Files: `tests/fuzz/fuzz-{ntcp2-blocks,sam-control,i2cp-message,i2np-database}.cpp`, `tests/CMakeLists.txt`, `.github/workflows/fuzz.yml`, `docs/testing.md`.
- [x] **[TEST-034]** Add a pure SSU2 negative block-framing regression.
  - Priority P1; Status Implemented / static; Pending CI compilation/tests. `test-ssu2-payload-blocks` covers DateTime/termination sizes, padding/termination ordering, truncated headers/overruns and per-state block whitelisting through `ValidateSSU2PayloadBlocks`; `test-i2np-database-bounds` pins DatabaseSearchReply truncation/count/trailing-byte behavior.
  - Files: `tests/test-ssu2-payload-blocks.cpp`, `tests/test-i2np-database-bounds.cpp`, `tests/CMakeLists.txt`, `docs/testing.md`.
- [x] **[TEST-035]** Add a UBSan-only lane and fail-closed fuzz environment.
  - Priority P0; Status Implemented / static; Pending CI tests. The sanitizer matrix gains `ubsan`; fuzz jobs set `ASAN_OPTIONS`/`UBSAN_OPTIONS` at job level (leak detection off), per-target logs/steps/summary, per-target artifact prefixes, seeded corpora and explicit `-max_len`. MSVC keeps its CTest per-test timeouts.
  - Files: `.github/workflows/{build,fuzz,build-windows}.yml`.
- [ ] **[TEST-036]** Remaining security coverage and dynamic evidence.
  - Priority P2; Status Pending. High-value open regressions: SSU2 long-header/AEAD-no-reply/ACK/clock-skew/token/receive-window, NTCP2 SessionRequest/data-block decision, Ratchet NEXT_KEY/inbound-tag edges, netDb store-cap accounting/RouterInfo address snapshots, tunnel IV/gateway/1028-byte framing, SAM secret redaction/subsession/write-queue bounds, I2CP CreateLeaseSet2 atomicity/Destroy-ID/key-publication race, torrent tracker deadline/DHT queue policy/PEX window/SAF missing document, JNI host string bounds, privsep violation budget/cancel-no-replay, and Android SAF retire-generation. No fuzzer/sanitizer/workflow/device run exists for this tree.

## Source documentation and audit continuation (2026-10-26, static)

- [ ] **[DOCS-013]** Review and document C++23, Java 25, Perl and shell source contracts progressively.
  - Priority P1; Status Partially implemented / static; Pending CI compilation; Pending CI tests. The permanent source documentation policy is in `AGENTS.md`; conventions and the manual generation lane are in `docs/source-documentation.md`. The 2026-10-26/27 passes covered native protocols, crypto/netDb, IPC/daemon, torrent/client services, TUI/tools, Android service/SAF/JNI, Perl and service/packaging scripts. The 2026-10-31 continuation inventoried maintained source/config formats and reviewed native C++/headers, Java/AIDL/XML, tests, tools/scripts, platform support, CMake, workflows, OpenBSD port, service/package files and sample configuration. Existing comments were corrected or reflowed where they were inaccurate, ambiguous or overlong; useful contracts were added for ownership, locking, bounds, trust boundaries and failure behavior. Comment prose defaults to concise technical US English/ASCII and 72 columns. Continue reconciling the tracked findings and run the manual `source_docs` lane; static review does not validate generated Doxygen/Javadoc.
  - The current i18n source-comment reflow is Implemented / static:
    native/TUI, Android, Perl and CMake prose now uses natural paragraphs
    within 72 characters, including prefixes. Non-comment source was
    compared against the pre-reflow working files. Generated Doxygen and
    Javadoc rendering remains Pending CI tests; see `PROGRESS.md`.
  - Continued contract documentation is Implemented / static for worker
    framing/storage, Android presentation/settings, Perl validator scope,
    Shell orchestration, installed CMake discovery, diagnostic artifacts,
    systemd/OpenRC/runit supervision and Debian staging. Corrected authority
    and rollback overclaims; generator validation remains Pending CI tests.
- [ ] **[DOCS-014]** Reconcile source TODO/FIXME/XXX markers with tracked work.
  - Priority P2; Status Pending. Static text inspection found existing candidates in transport/streaming, client configuration, torrent RPC placeholders, crypto, SAM and tools. Review each against `TODO.md`, distinguish obsolete notes and string literals from real work, and add stable task references where appropriate. The CI candidate collection is not proof that all markers are tracked.
- [x] **[DOCS-015]** Repair source-comment defects found during the documentation pass.
  - Priority P0; Status Implemented / static; Pending CI compilation. `libi2pd_client/HTTPProxy.cpp` had a literal `*/` inside the `X-Forwarded-*` prose that closed the block early and left the following statements parsed as comment text; the block is restored and the header list documented without `*/`. `libi2pd/FS.h` `@param` names now match `cmdline_datadir`/`cmdline_certsdir`; the unnamed `Log::Append` parameter no longer carries an impossible `@param`; the Android manifest now attaches the router-owner explanation to `RouterService`, not the separate SAF broker.
  - The 2026-10-31 comment audit found 15 Doxygen blocks in eight test files whose wrapping had repeated `/*` openers and omitted the closer. The blocks are restored; CE-037 records that no CI run includes this local revision. Keep the row open until C++ compilation and source-doc generation pass.
  - Also corrected checker drift exposed by the pass: `check-build-system` now restricts Crypto.h fallback checks to `I2PD_OPENSSL_PROBES` (the OpenBSD `imsgbuf_get` probe is not a crypto capability), `check-control-security` matches the multiline `RequestDestinationWithEncryptedLeaseSet` call, and `android/LICENSE`/`tools/LICENSE` carry the `BSD-3-Clause` SPDX identifier the legal checker expects; a Shepherd comment was reworded so the forbidden wait-loop scan does not match prose.
  - Files: `libi2pd_client/HTTPProxy.cpp`, `libi2pd/FS.h`, `libi2pd/Log.h`, `android/app/src/main/AndroidManifest.xml`, `android/LICENSE`, `tools/LICENSE`, `tests/check-{build-system,control-security}.cmake`, `docs/source-documentation.md`, `openi2pd-documentation`/C++/Android/TUI/tooling/packaging skills, `tests/check-agent-skills.cmake` (policy phrases). CE-037 additionally repairs Doxygen delimiters in `tests/test-{android-daemon-lifecycle,datastorage-client,http-proxy-limits,privsep-log,privsep-openbsd-policy,privsep-worker-identity,privsep-windows-ipc,privsep-windows-isolation}.cpp`.
  - Validation: `git diff --check`, source inspection, malformed-opener scan, `check-agent-skills`, `check-doc-links`, `check-doc-nav`; no Doxygen/Javadoc/compiler run. Documentation generation and native compilation remain Pending CI.
- [ ] **[DOCS-016]** Reconcile duplicate task identifiers in the historical inventory.
  - Priority P2; Status Pending. A static scan found repeated task IDs beyond the collision introduced and corrected during the 2026-11-02 CI audit. Identify duplicate row definitions, check every `TODO.md`/`ROADMAP.md`/`PROGRESS.md`/technical-doc reference, then assign stable unique IDs without rewriting historical evidence or conflating task status.
- [ ] **[CONC-028]** Documentation review lifetime/threading follow-ups.
  - Priority P1; Status Pending. `Streaming::ReadSome()` mutates the receive queue from the caller thread while the rest of `Stream` is service-thread-only (`libi2pd/Streaming.h`); `UDPTunnel` ACK-timer and `TorrentsTunnel` magnet/metadata posts capture raw `this`; `Daemon::StopPrivsepWorkers` startup artifact-worker cleanup is now Implemented / static (CONT-013); `Win32NetState` can double-Release COM pointers and reports online on a disconnected result. Define owner/generation barriers and cleanup before changing callers; add lifetime/restart regressions.
- [ ] **[SEC-032]** Documentation review validation/state follow-ups.
  - Priority P1; Status Partially implemented / static; Pending CI compilation; Pending CI tests. Reseed explicit reload now revokes removed anchors and counts usable identities (CONT-014); normal netDb jobs already construct a fresh reseeder. IRC and unique-local direct-call boundaries now reject absent identity before use (CONT-015); ordinary authenticated Streaming acceptance already supplies identity. RedDSA wrapper checks/cleanup are implemented (CONT-011), while nested point-operation failures remain open. Duplicate SAM registration ownership is Implemented / static (CONT-018). Family trust reload still needs cached FamilyID invalidation; its filename-based load count is corrected.
- [x] **[SEC-033]** Prevent Streaming NACK-count wraparound before the 8-bit wire field.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `Streaming.cpp` accumulated `numNacks` in `uint8_t` and then compared it with `>= 256`; the counter wrapped, so the saved-packet cap could be bypassed and `m_SavedPackets` could grow. Both accumulation loops now use `size_t` and cast once at the one-byte serialization point after the `< 256` guard. No wire format change. Prepare a NACK-gap/saved-packet bound regression in `test-streaming-*`; no test was executed.
  - Files: `libi2pd/Streaming.cpp`, pending regression.
- [x] **[PRIVSEP-032]** Close the OpenBSD imsg channel on every failed send after enqueue.
  - Priority P1; Status Implemented / static; Pending OpenBSD CI compilation/tests. `ImsgChannel::Send` previously closed only on timeout; `poll` failure, `POLLNVAL`, `POLLERR`/`POLLHUP` and a hard `imsgbuf_write` error left a partially queued frame and a live channel, so a later send could replay a mutation. All post-enqueue failure paths now `Close()` before returning. The `MAX_IMSGSIZE` ceiling, fd passing and connection-scoped credentials are unchanged. Prepare an OpenBSD imsg send-failure/no-replay regression when the imsg test fixture can simulate poll/write failure.
  - Files: `privsep/OpenBSDImsg.cpp`, `tests/test-privsep-openbsd-imsg.cpp` (pending case).
- [ ] **[TOOL-018]** Documentation review tooling/checker follow-ups.
  - Priority P2; Status Partially implemented / static; Pending CI compilation; Pending CI tests. `check-vectors.pl` now exits non-zero for `UNEXPECTED-PASS`; its temporary SAM regression pins the failure. `maintenance-checkers.t` retries `EINTR`, distinguishes waitpid errors, signals and normal exits, and has synthetic/child regressions (the POSIX-specific cases skip on Win32). Remaining: `i2pdctl` documentation's HTTPS-only mismatch; `check-i18n-catalogs.pl` unescape ordering; `famtool` certificate/key pair transactionality; and the separate `TerminalWin32::Put` width issue (tracked under TUI-014). These changes are Implemented / static and await CI; other listed issues remain open.
- [ ] **[WIN-014]** Correct Win32 tray and network-state defects reported by the documentation pass.
  - Priority P2; Status Partially implemented / static; Pending CI compilation. Fixed by RT-026: the duplicate `nid.uFlags` assignment (dead `notify` branch) is removed, the missing direct includes are added, the supervisor test checks its optional snapshots, and `test-win32-shutdown-deadline` is now in the MSVC target and selection lists. Still open: `NIM_DELETE` with an uninitialised `NOTIFYICONDATA`; `Win32NetState.cpp` ignores `CoInitialize` failure, does not null released sink pointers and can report online from a disconnected result. These need a Windows runtime lane; keep the AppContainer/service split unchanged.
- [ ] **[PKG-028]** Documentation review service/packaging follow-ups.
  - Priority P2; Status Partially implemented / static; Pending CI tests. The static Debian postinst now rejects unknown phases, handles `triggered)`, quotes `$I2PDUSER`/`$I2PDHOME`, and follows the same configurable/reconfigure and abort/triggered phase policy as the regular package (pinned by `check-packaging.cmake`). Remaining open items: `contrib/upstream/sync.sh --docs` is only honoured as the first option; `contrib/static/build-musl.sh` pins neither the Alpine image digest nor a repository snapshot (`packaging.yml` digest input is optional and does not pin apk package versions); reproducibility evidence remains absent. Review upgrade/purge safety and pinning before changing scripts; no local script or package run.
- [ ] **[SEC-030]** Reject truncated tunnel fragment and I2NP headers before reading fields.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. `TunnelEndpoint.cpp` checks the fragment header width and assembled I2NP header before reading them; `test-tunnel-endpoint-fragments` prepares truncation cases. Review with ASan/UBSan in manual CI.
- [ ] **[CONC-015]** Audit ratchet remote-static-key snapshot lifetime.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Current `GetRemoteStaticKeyIdentity()` returns a locked thread-local snapshot; `Streaming.cpp` still calls `GetRemoteStaticKey()` separately at a point to review under AUDIT-DEC24-10. Keep publication single-snapshot.
- [ ] **[CONC-016]** Review queue wakeup and timed-wait semantics.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `Queue::Wait` uses a predicate and documents `usec` as milliseconds; `WaitForData()` pairs stop with the queue predicate. Keep lost-notification/spurious-wakeup regressions.
- [ ] **[TORRENT-013]** Reject wrong element types in bencoded string lists.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `ParseStringList` rejects a complete list when any item is not a byte string rather than silently omitting it. Prepared regressions cover mixed metainfo paths, bencode lists and DHT `values`; compatibility with peers sending invalid mixed lists remains pending CI.
- [ ] **[CONC-017]** Bound and close accepted torrent RPC sessions.
  - Priority P0; Status Implemented / static; Pending CI tests. The listener
    bounds sessions and engine work, fences dispatch across Stop, and arms
    independent deadlines. The RPC regressions cover over-capacity admission,
    listener restart and a request expiring before engine admission.
- [ ] **[CONC-018]** Fence torrent magnet tracker publication across removal and shutdown.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `AddMagnetState()` posts `[self, torrent]` and timer callbacks hold weak owner/generation; synchronous discovery lambdas stay call-local. Preserve removal/restart regressions.
- [ ] **[CONC-019]** Audit I2PControl self-thread shutdown lifetime.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `Stop()` joins the control worker before closing sockets/draining or restarting the context; self-thread stop defers owner join and `Start()` drains stale handlers without spinning. Keep self-stop/restart regression coverage.
- [ ] **[ANDROID-032]** Bound direct SAF creator operations against non-cooperative providers.
  - Priority P1; Status Pending. `TorrentSafCreator` reads on `safWorker` directly; its cancellation deadline cannot force a provider that ignores cancellation to return, and the broker watchdog does not cover this path. Define bounded process recovery and test a provider that ignores cancellation.
- [ ] **[ANDROID-033]** Make persisted router-state transitions atomic across readers and writers.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Read/modify/write commands now use `updateRunState` under `runStateLock`; `RouterRunState.saveIfNewer` compares precomputed candidate generations under the same monitor and rejects stale/equal candidates. The JVM regression covers a stale drain after newer running/draining/cancel transitions and a same-generation conflict. Persisted keys/schema are unchanged. Native/listener side-effect ordering still depends on FIFO `ownerExecutor`; Android Java 25/JVM/device CI remains pending.
- [ ] **[ANDROID-034]** Review Android exception redaction before publishing snapshots.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `RouterService.describe()` now delegates to pure-JVM `RouterErrorText`, which maps failures to a closed set of generic categories without traversing messages, causes, class names or stack traces. `RouterErrorTextTest` uses path/provider/secret markers in both wrapper and cause. The Android Java 25, JVM unit and API 29 instrumentation lanes have not validated this change.
- [ ] **[ANDROID-035]** Fence SAF completion publication after service destruction.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `TorrentSafCallbackPublisher` captures the accepting `ServiceOwnerEpoch`, posts progress/completion to the main handler and re-checks the epoch at delivery. Integrated into SAF import, create (progress and result) and export, including invalid/rejected requests. Retirement suppresses both callbacks already queued and callbacks enqueued later by a provider; provider cleanup may still finish. JVM regressions cover both retirement orderings and current-owner delivery. The callback executes under the epoch monitor and must stay short. Android Java 25/JVM/API 29 device CI remains pending.
- [ ] **[CONC-020]** Retain ratchet session authority for reordered streaming packets.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Saved/pre-SYN packets clear `packet->from` before retention; retain out-of-order/session-expiry regressions.
- [ ] **[CONC-021]** Remove synchronous reads from I2P tunnel connection handling.
  - Priority P1; Status Partially implemented / static; Pending CI compilation; Pending CI tests. `I2PTunnelConnection::I2PConnect` now only sends and starts asynchronous stream receive; remaining closed-stream `ReadSome` drains and BoostStream affinity are tracked by AUDIT-DEC24-10.
- [ ] **[CONC-022]** Fence SAM and I2CP shutdown callbacks across timeout and restart.
  - Priority P1; Status Pending. `SAMBridge::Stop` still needs callback lifetime and timeout review. I2CPServer lifecycle is now implemented statically under CONC-032; its previous raw-owner posts and timeout fallback were removed. Define lifetime and generation authority through shutdown/restart and prepare a queued-callback timeout regression.
- [ ] **[SEC-031]** Reject unsafe SysV pidfile values and executable checks.
  - Priority P0; Status Implemented / static; Pending CI tests. The no-helper fallback rejects zero and non-canonical PID strings before `kill`; when procfs exposes an executable, failure to resolve the configured daemon rejects the match. `check-services.cmake` pins the two failure paths. PID reuse between comparison and signal, and hosts without readable procfs, still need platform-specific review.
- [ ] **[CONC-023]** Establish a shared admission barrier for `ServiceAcceptor` shutdown.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. `I2PService` tracks a handler admission generation; `AddHandler`/`AdmitSession`/`ReplaceHandler` reject stopped or stale generations; HTTP/SOCKS handovers terminate refused candidates; `ClearHandlers` serializes teardown on the destination executor unless unavailable. BOB uses base Start/Stop. Check-control-security pins the barrier; regression prepared in test-http-proxy-limits.
- [ ] **[CONC-024]** Audit `SocketsPipe` destruction without prior termination.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Destructor closes sockets independently of registry notification using error-code overloads; active termination weak-locks self before Done. The equivalent SOCKS destructor path now weak-locks self, uses portable parameterless timer cancellation and error-code socket closure and checks its optional server before releasing UDP state. Existing tunnel-stop target covers unstarted destruction and repeated termination; negative source contracts pin both paths. Cross-thread teardown remains a separate audit area.
- [ ] **[CONC-025]** Audit Garlic session owner lifetime across shutdown.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `GarlicOwnerToken`/`GarlicOwnerLease` provide shared-weak or active-use owner retention with cleanup token rotation; ECIES call sites load one lease per operation and `SymmetricKeyTagSet` uses token-only `OwnerAuthority`. Regressions prepared for owner retirement and cleanup barriers.
- [ ] **[CONC-026]** Make local-destination creation atomic for duplicate keys.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. All five factories return the registry winner and serialize its Start outside the registry mutex. Conflicting ReplaceLocalDestinationHash preserves both entries and inserts before erasing the original. Eight-creator duplicate-key and conflicting-hash regressions are prepared in the existing registry target. Global Stop/reload, concurrent deletion and initialization-exception recovery remain separate limitations.
- [ ] **[SERVICE-014]** Validate systemd logging selection and precedence.
  - Priority P2; Status Pending. The packaged unit passes `--log=stdout`; the file-log instructions now require replacing `ExecStart` as well as setting `log = file`. Verify command-line/config precedence and the drop-in on a manual systemd run; no manager was started during this review.
- [ ] **[CONC-027]** Retain `ClientDestination` authority through timed shutdown.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. `ClientDestination::Stop()` captures a weak owner and heap sync state; stop completion and timeout ownership are retained. Keep timeout/late-execution regression coverage.
- [ ] **[CONC-032]** Serialize I2CPServer start/stop and drain session teardown on its owner thread.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Dedicated jthread and shared executor replace inherited lifecycle. Generation/admission barriers fence accepted connections, including pre-session peers; controller Stop joins before exclusive executor teardown and cancellation drain. Separate lifetime authority protects external session publication; stopped snapshots retain executor lifetime. No lifetime lock spans producer joins. Prepared regressions cover duplicate lifecycle calls, silent/partial peers, interleaved restart, Stop during drain, self-stop, retained snapshots and publication racing facade destruction. Destruction requires the control thread; callers must not dispatch the borrowed executor. RunnableI2CPDestination and SAM lifecycle remain separate work.
- [ ] **[BUILD-024]** Correct the third layer of failures in current manual CI runs.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Runs 40419430023, 40419433360, 40419436959, 40419440596 and 40419444535 all used published SHA `0da3aed0f255d801cf9e85ab1cf155b7175d24e2`. Corrected the const X.509 issuer helper signature; reseed test fixture map insertion; Windows IPC request/reply direction and per-generation restart timing assertions; Android opaque tunnel-name expectation; Doxygen `len1` parameter; ShellCheck SC2015; static-PIE wording; and package-specific Debian Lintian override. Detailed evidence and obsolete prior-SHA diagnostics are in `docs/ci/COMPILATION-ERRORS.md` CE-014..CE-021.
  - Files: `libi2pd/Crypto.h`, `tests/test-reseed-{lifecycle,redaction}.cpp`, `tests/test-privsep-windows-{ipc,supervisor}.cpp`, `android/app/src/test/java/dev/uhden/i2pd/router/RuntimeAdminPolicyTest.java`, `android/tools/java25-probe/check-config.sh`, `libi2pd/I2NPProtocol.h`, `.github/workflows/packaging.yml`, `debian/*lintian-overrides`, `tests/check-packaging.cmake` and tracking/docs/skills.
  - Validation: static source/diff review only when this correction was recorded; the subsequent published `cec24388` manual batch is tracked separately under BUILD-025/CE-022..CE-027. Do not attribute that batch to fixes made after its SHA. Targets not reached by a job remain unvalidated. No commit or push.
- [ ] **[BUILD-025]** Correct the fourth layer of compile failures reported on `cec24388`.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Runs 40504357198 (Linux/Android), 40504361287 (OpenBSD), 40504365634 (Windows), 40504369803 (Fuzzing) and 40504374509 (Packaging) all used SHA `cec243883ab41037401c25b6a5be7e64bfd56b66`. CE-022 fixes the common lifecycle test's protected `RunnableService::IsRunning()` call with a test-only observer; CE-023 places variadic `snprintf` code inside the non-empty `if constexpr` branch; CE-024 replaces the Clang-rejected `constexpr initializer_list` with `std::array`. CE-025 moves the AGP R8 cache probe after the APK D8 step; CE-026 updates Debian smoke to expect its compressed `ChangeLog.gz`. CE-027 Lintian generated-postrm duplicate updaterc remains in investigation. CMake source/link inventory and NTCP2/SSU2/crypto/netDb/client reconnaissance found no new demonstrable source/link defect.
  - Files: `tests/test-runnableservice-lifecycle.cpp`, `i18n/I18N.h`, `tests/fuzz/fuzz-torrents-extensions.cpp`, `.github/workflows/build.yml`, `debian/tests/smoke`, `tests/check-packaging.cmake`, relevant skills and `docs/ci/COMPILATION-ERRORS.md`.
  - Validation: static inspection only. No compiler, configure/build, CTest, Gradle, fuzzer, lintian, package runtime or workflow was run on these corrections. All compile fixes remain Pending CI compilation; workflow/package checks remain Pending CI validation.
- [ ] **[BUILD-026]** Correct compile and package failures reported on `b25d0c3a`.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Exact-SHA runs: Linux/Android [40532383635](https://github.com/daviduhden/openi2pd/actions/runs/40532383635), OpenBSD [40532389857](https://github.com/daviduhden/openi2pd/actions/runs/40532389857), Windows [40532395786](https://github.com/daviduhden/openi2pd/actions/runs/40532395786), Fuzzing [40532402554](https://github.com/daviduhden/openi2pd/actions/runs/40532402554) and Packaging [40532412220](https://github.com/daviduhden/openi2pd/actions/runs/40532412220) all ran commit `b25d0c3a31a65e13001629522c10db949cdeda2d`. CE-028 fixes the parent namespace lookup in `test-tunnel-build-records.cpp`; CE-029 disambiguates the Android SAF fixture's `queryChildDocuments` overload; CE-030 expects Debian's compressed `README.md.gz`. CE-027 is now traced to the static package's explicit `update-rc.d` plus `dh_installinit`'s generated call; the duplicate explicit call is removed. At that historical revision the maintenance setup-python action was SHA-pinned; PERL-010/011 now replace that dependency with Perl.
  - Files: `tests/test-tunnel-build-records.cpp`, `android/app/src/androidTest/java/dev/uhden/i2pd/router/TorrentSafProviderCancellationTest.java`, `debian/tests/smoke`, `tests/check-packaging.cmake`, `contrib/static/debian/i2pd.postrm`, `.github/workflows/agent-maintenance.yml`, relevant skills and `docs/ci/COMPILATION-ERRORS.md`.
  - Validation: exact-SHA CI confirmed the causes above. Corrections were reviewed statically only and remain Pending CI compilation/tests/package validation. Fuzzing passed on the uncorrected SHA. MSVC still reports two runtime CTest assertions, separate from compile/link. No local compiler, configure/build, CTest, Gradle, Lintian or package run.

## 2026-11-02 continuation: integrated static increments

- [ ] **[CONT-001]** Bound torrent RPC lifecycle and authorization snapshots.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Shared callback authority, cap16 session admission, 8 KiB headers, 30-second IO timers, stop/restart draining and atomic route/auth replacement implemented. Focused lifecycle regressions use the existing torrent security target. Synchronous engine waits can delay timers/Stop; asynchronous engine completion remains open.
- [ ] **[CONT-002]** Correct upstream IPv6 authority-only URL parsing.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Adapted `cca605c044d56d722689abd94abc2b02e6cb732b`; two URL regressions prepared. Eight upstream commits through `e485e138c713dff2ff81bfba112c086da3fe7793` classified in `docs/upstream-sync.md`.
- [ ] **[CONT-003]** Correct EdDSA reference digest bounds and destination randomness failure.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. RT-027/TF-069 exact-SHA fixture used 32 bytes for SHA-512 writer/64-byte verifier reader; helper now returns an owning 64-byte array. Its relationship to historical unsymbolized PCs remains unverified. Destination lookup randomness fails before key registration/transmission, publication randomness schedules retry, and lookup temporary keys are cleansed. Duplicate weak-owner local declaration removed; negative source contracts prepared.
- [ ] **[CONT-004]** Fail closed when tool crypto initialization fails (TOOL-019).
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Shared guard records provider readiness; twelve production consumers and the RouterInfo fixture reject failure before key operations with a fixed non-secret stderr diagnostic. TOOL-019 now includes typed DEL/backslash/length/empty-name diagnostics without rejected operands; execution remains pending CI.

- [ ] **[CONT-005]** Require verified worker stability before restart-budget renewal.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Data/router clients share platform-independent NoteReady/NoteStable policy: eight unstable failures are terminal until explicit Start; only a matched valid reply after 60 seconds in the same generation renews the budget. Failed replacement configuration closes worker/channel. Pure-clock and client regressions prepared. TF-068 is the published Configure-reset bug, not contrary evidence against the local reset removal.
- [ ] **[CONT-006]** Correct Windows fixture assumptions and retain unknown failures.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. TF-063 tools-cli embedded-NUL fixture omits its irrelevant newline to avoid CRLF-dependent hex. TF-061 first-instance fixture leaves capacity for a control instance, captures GetLastError immediately and prints its value while preserving ERROR_ACCESS_DENIED. Original error value was not retained, so capacity-confounding remains a hypothesis. MSVC protocol/pipe-name/isolation heap corruption remains unresolved pending PageHeap/minidump evidence.

- [ ] **[CONT-007]** Bound Android SAF task retention under blocked providers.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. One SAF worker admits at most sixteen queued tasks with AbortPolicy, preserving existing rejection outcomes and epoch-fenced callbacks. Pure-JVM regressions cover saturation without caller execution, recovery and shutdown rejection. Providers may ignore interruption; mandatory cleanup/control queues need their own policy and are unchanged.
- [ ] **[CONT-008]** Report stored torrent metainfo through RPC.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. torrent-get comment/creator copy existing engine metainfo into owning JSON values instead of constant empty placeholders. Existing security target adds a loopback roundtrip for escaped text and missing fields; peer comment exchange is a separate feature.
- [ ] **[CONT-009]** Prevent recurrence of deprecated timer-cancel overloads.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Corrected recent SOCKS/RPC timer cancel(error_code) calls; socket overloads retain their error-code closure path. Extended compile-free contracts to all four affected client sources. Documentation now distinguishes deprecated Boost 1.74 overloads from current API removal; CE-008 historical run does not validate local fixes.

- [ ] **[CONT-010]** Share and validate BEP 9 metadata across peers.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. One 8 MiB assembly per torrent uses numeric connection leases, exact 16 KiB/final lengths and negotiated total_size; only hash-checked complete info is published. Expiry/disconnect release leases; hash failure resets with bounded cooldown. A competing size gets a bounded preference after progress stalls, independent of renewal order, and that preference expires. Engine-interop regressions carry security/memory labels. Live Java/wire exchange and endgame remain open.
- [ ] **[CONT-011]** Harden RedDSA provider failures and secret cleanup.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. RAII owns EVP/BN contexts; nonce/digest buffers and scalar intermediates are cleansed. Checked RNG/transcript/scalar/encoding failures zero the signature, preserving message overlap. Positive/overlap/missing-input regressions and negative source guards are prepared. Unchecked allocation/operation failures inside shared point helpers remain open for a fallible-interface refactor; no complete allocator-fault safety is claimed.
- [ ] **[CONT-012]** Prepare code-only Windows heap diagnostic evidence.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Manual heap_diagnostics input runs allowlisted MSVC images under installed CDB/PageHeap after ordinary CTest, with deadline/process cleanup and per-image flag removal. Optimized Release EXE/PDB artifacts are retained; debugger commands are limited to code/event output by a checked allowlist and negative maintenance fixtures. Missing tools fail the optional diagnostic explicitly. TF-062 heap corruption remains unresolved; no debugger was run locally or remotely for this change.
- [ ] **[CONT-013]** Reap initialized storage workers on Unix startup abort.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. StopPrivsepWorkers now revokes installed artifact/router callbacks before stopping/resetting both clients, including dataStorage created during init. Router persistence keeps a rejecting callback; delegated artifact writes fail closed without a backend. A negative compile-free contract pins coverage and revocation order; process rollback evidence remains pending CI.
- [ ] **[CONT-014]** Replace reseed trust on explicit reload and count usable identities.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Old anchors are revoked before directory access, including failed reloads. Public-certificate regressions cover invalid files, duplicate signer copies, removal and missing directories. Equivalent Family counting now uses inserted map entries; family revocation remains Pending because RouterInfo caches numeric family IDs.
- [ ] **[CONT-015]** Reject absent identities at direct tunnel boundaries.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. IRC factory/write and Linux unique-local connect fail before credential formatting or socket mapping. Synthetic regressions are prepared. Streaming's authenticated accept path already guarantees identity; neighboring SAM/BOB dereferences are not demonstrated network-reachable null faults.
- [ ] **[CONT-016]** Observe SAF import cancellation and release obsolete grant modes safely.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Reader cancellation checks bracket every read, including EOF; RouterService supplies its cancellation authority. Old grants release both modes after committed mapping changes and reference checks under dedicated nonreentrant process-local authority. Contention fails without waiting; broker locks remain separate. JVM/instrumentation regressions are prepared; blocked providers and multiprocess grant writers remain separate limitations.
- [ ] **[CONT-017]** Persist unresolved magnets through bounded native recovery records.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Bounded 16 KiB records and hash-only worker authority preserve hints/pause; startup budgets are 256 records, 4096 visits and 64 MiB. Failed or incomplete pause-policy scans withhold resolved recovery. Fallback retirement requires durable metainfo plus settings for the same instance. Codec, worker, crash-window, malformed-policy, duplicate-pause and display-name deletion regressions are prepared; advanced SNARK-012 peer policy remains Pending.
- [ ] **[CONT-018]** Preserve SAM session ownership on duplicate registration.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Typed registration failure never returns the incumbent to a competing creator; destination Acquire occurs only after successful insertion. Direct insertion regression preserves the original type, registry and reference count. Fixture initializes crypto/config explicitly. Live interoperability remains pending CI.

## 2026-11-04 continuation: transport, torrent, tooling and Android

These rows are Implemented / static only. No local compiler, configure/build,
CTest, sanitizer, Gradle/device, Perl execution, packaging or workflow was
run for this increment; every item is Pending CI compilation and Pending CI
tests until the exact published revision passes a manual lane.

- [ ] **[CONT-019]** Make SSU2 encryption and frame sizing fail closed.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. PeerTest, HolePunch, TokenRequest and Retry now refuse to transmit or charge bytes when AEAD encryption fails, and pass the real stack capacity to the helper. `ProcessNextPacket` and the proxy path reject a frame above `SSU2_MAX_PACKET_SIZE` before parsing; `ProcessData` bounds decryption by `sizeof(payload)`. `tests/check-control-security.cmake` pins the seams; `test-eddsa` covers the related Ed25519 encoder failures.
- [ ] **[CONT-020]** Require a real X25519 provider capability.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. `CryptoCapabilities::x25519` is probed with a keygen/raw-public-key round trip on OpenSSL 3/4 and LibreSSL, `InitCrypto` fails when it is absent, and the unused `aes256Ctr` claim is removed. `test-openssl-capabilities` asserts X25519. Provider-matrix evidence remains pending.
- [ ] **[CONT-021]** Bound torrent resume persistence and expose swarm availability.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Routine per-piece saves use a 120 s monotonic throttle (`UpdateTorrentResumeFile`) while stop, removal, completion and shutdown stay immediate. `CreateAvailableBitfield` clamps and unions established peer bitfields; RPC adds `piecesAvailable` without changing `pieces`. Missing `.part` promotion now marks the torrent filesystem-error, invalidates covering pieces on the service thread and persists the corrected bitmap. TUI pause/resume uses an exact closed status-token classifier. Datagram Stop clears queued messages. Regressions extend `test-torrents-priorities` and `test-datagram-version-dispatch`.
- [ ] **[CONT-022]** Close tool and Perl contract gaps.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. `verifyhost` now rejects provider-init failure and writes all rejection diagnostics to stderr; the inventory checker detects every crypto-guard identifier instead of a literal variable name. Perl syntax/critic inventories include the maintained Doxygen, workflow, Javadoc and comment-integrity programs, and `perl-cpp-comment-integrity` is registered. The i18n unescape is one left-to-right pass. Static Debian scripts quote variables and use the same phase/exit policy as the main package; `check-packaging.cmake` pins it.
- [ ] **[CONT-023]** Harden the Android Java 25 guard and metric accessibility.
  - Priority P1; Status Implemented / static; Pending Android CI/device tests. The API-29 denylist rejects Java 21 `SequencedCollection` methods, `String.stripIndent`, `Math.clamp` and `Thread.threadId` with a positive/negative self-test. Metric label TextViews declare `android:labelFor` in dashboard, statistics, tunnels and network layouts, and `UiContractTest` asserts the association. AAPT2/Lint/device/TalkBack evidence remains pending.
- [ ] **[CONT-024]** Classify the 2026-11-04 upstream openssl window.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. The reviewed range `e485e138..2b92f2d4` (seven commits) is recorded in `docs/upstream-sync.md`: datagram queue clearing, resume throttling and `piecesAvailable` are adapted; connection replacement is deferred on identity-keyed removal; the intrusive receive queue and browser display changes are rejected as unsafe or incompatible.

## 2026-11-04 — OpenBSD pledge hardening: no exec, no error

- [ ] **[OPENBSD-SBX-13]** Remove `exec` and `error` from every pledge policy.
  - Priority P0; Status Implemented / static; Pending OpenBSD CI compilation; Pending OpenBSD/LibreSSL tests. `exec` and `error` are absent from the known-promise table and rejected by `BuildOpenBSDPolicy`, `ParseOpenBSDPledgeFile` and `ApplyOpenBSDPolicy`. No policy builder appends either name; the runtime promise checker also rejects them. The log supervisor pledges only `stdio proc`, creates one active and one reserve worker before the policy and promotes the reserve without executing. The on-demand torrent-storage broker is disabled because it required fork/exec after its sandbox; `isolatedstorage=true` fails closed on OpenBSD until an exec-free provisioning protocol exists. The core creates every worker while unpledged, installs a first pledge with `unveil`, then drops to runtime; no phase contains `exec`, `error` or `id`. `tests/test-privsep-openbsd-policy` and the compile-free control-security contract pin the boundary; the storage-broker OpenBSD target skips with 77.
  - Files: `privsep/OpenBSDSandbox.{h,cpp}`, `privsep/Supervisor.{h,cpp}`, `privsep/Capabilities.h`, `daemon/Daemon.cpp`, `daemon/UnixDaemon.cpp`, `tests/test-privsep-openbsd-policy.cpp`, `tests/test-privsep-capabilities.cpp`, `tests/test-torrent-storage-openbsd.cpp`, `tests/check-control-security.cmake`, OpenBSD/privsep skills and security docs.
  - Residual: the one reserve limits log-worker replacement; after it is exhausted logging is dropped rather than executing a replacement. A secure exec-free storage-worker provisioning design (pre-created pool, typed channel, root descriptor handoff) remains Pending. No OpenBSD/LibreSSL build, pledge runtime, broker or service test was executed.

## Continuation: registry, completion and grant authority

- [ ] **[CONT-025]** Retire peer registry entries before queued close.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Idle rotation frees its slot synchronously; stale teardown cannot erase a same-identity replacement. Existing verify-parity target prepares full-capacity and stale-owner regressions. Incoming duplicate replacement policy remains separate.
- [ ] **[CONT-026]** Fence torrent completion and NTCP2 promotion ownership.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Completion snapshots selection and revalidates exact instance before publication; NTCP2 completion releases only its own address slot. Negative source contracts prepared. In-flight disk calls and adjacent raw-owner lifecycle paths remain under CONC-025.
- [ ] **[CONT-027]** Preserve SAF grant modes and payload adoption.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Import/create/export hold bounded process-wide leases including zero-new-mode borrowers. Mapping detach and failed-selection rollback defer revocation until the final borrower retires; prior modes survive rollback. JVM and contention instrumentation regressions prepared. External-process consumers, blocked providers and failed framework cleanup remain limitations.
- [ ] **[CONT-028]** Reconstruct OpenBSD promise and spawn authority.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Reviewed core, supervisor, role profiles, launcher barrier and null execpromises; corrected stale launcher/storage documentation. See docs/security/openbsd-validation.md for prior/current promises by role. Broker provisioning remains Pending; no full-isolation claim.

## Continuation: executor and worker response authority

- [ ] **[CONT-029]** Keep idle services runnable and drain admitted work.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. RunnableService owns an optional per-run executor work guard; normal run completion exits rather than spinning. Draining Stop does not lose work when it precedes thread entry. Existing lifecycle target prepares idle/restart/drain/exception regressions; self-destruction and overlapping control-thread lifecycle calls remain separate risks. TF-070/RT-031 retain exact-run evidence.
- [ ] **[CONT-030]** Publish NTP work before thread launch and retire old queues.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Sync is posted before launch, failed launch consumes inert queued work, normal exhaustion exits, and shutdown drains after join under revoked authority. Existing NTP target prepares empty-run regression; source contract pins order and cleanup. UPnP/I2PControl/Transports equivalents reviewed.
- [ ] **[CONT-031]** Bound NTCP2 pending source prefixes consistently.
  - Priority P1; Status Partially implemented / static; Pending CI compilation; Pending CI tests. Both acceptors/promotion/removal canonicalize IPv4 /32, IPv6 /64 and mapped IPv4; owner checks remain. Existing handshake-bounds target prepares host-rotation/scope/reuse vectors. NET-172 established-session cap, individual deadline and broad stop barrier remain open; shared-/64 handshakes now serialize.
- [ ] **[CONT-032]** Keep torrent recheck callbacks within lifetime and thread authority.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Verification queues weak owners and checks stopped/removed/exact instance; completion selection runs on service after disk persistence. Cancellation releases the atomic active flag without discarding the cursor. Negative source contract extended; live stop/restart/recheck sanitizer coverage remains pending.
- [ ] **[CONT-033]** Retire single-flight data-storage channels on invalid replies.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Type/payload/request/generation/artifact-kind correlation and typed Error operation are checked. Mismatch retires worker/channel before return; writes/removes are never replayed. Source regression prepared; live malformed-worker reply injection remains a coverage gap. Router/torrent storage equivalents already retire bad replies.
- [ ] **[CONT-034]** Retain exact sanitizer reproducer images and identity manifests.
  - Priority P1; Status Implemented / static; Pending CI tests. Manual Validation artifacts retain six allowlisted test executables with tested SHA, image hashes and explicit missing-image records. Workflow checker and negative maintenance fixtures pin retention. Historical RT-031 leaks remain unresolved; unpublished workflow changes have no execution evidence.

## Continuation: startup publication and bounded asynchronous input

- [ ] **[CONT-035]** Re-arm logger startup publication for every writer generation.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Start resets its predicate before thread creation under the startup mutex after the prior join. Repeated destination/restart assertions and source-order contract prepared. Exact-SHA TF-070 logger failure remains pending runtime confirmation; no queue-wakeup or leak hypothesis is silently closed.
- [ ] **[CONT-036]** Deadline the initial inbound NTCP2 SessionRequest read.
  - Priority P1; Status Partially implemented / static; Pending CI compilation; Pending CI tests. First 64 bytes have a dedicated 10-second service-owned timer; atomic generation revocation and weak cancellation dispatch protect successor arms. Read callback retains buffer ownership. Existing handshake-bounds target and source contract prepare cancellation/lifetime regressions. Later padding/PQ/SessionConfirmed phases and global socket ownership remain open NET-172 work.
- [ ] **[CONT-037]** Bound and cancel cold-piece serving before disk publication.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Peer queues/loads/sends share 32 requests and six active slots. Shared lifetime authority retains 1200 global load tickets and 256 MiB conservative scratch reservations through cancellation/removal. Exact CANCEL, permanent close admission and private whole-piece verification/cache warming are implemented; failures/epochs are applied on service. Cached-send state unwinds through ScopeExit and every native torrent SHA1 call checks failure. Scheduler/provider/source regressions prepared. Global retained-cache accounting, executing provider calls, generic async close, upload-slot selection and download endgame remain separate; no full BEP 6 parity claim.
- [ ] **[CONT-038]** Bound SAF creation text before retention and JNI copying.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Separate 8 MiB UTF-8 path and provider-ID/URI budgets, 255-byte names, malformed-surrogate rejection, full/final hash pre-append cap and independent JNI aggregate path allowance implemented. JVM/JNI regressions prepared. Provider cursor allocations and blocked provider IO remain outside these retention bounds; final metainfo cap is unchanged.

## Continuation: reply ownership, upload fairness and form authority

- [ ] **[CONT-039]** Break pending ratchet receive correlation cycles.
  - Priority P0; Status Implemented / static; Pending CI compilation; Pending CI tests. Pending receive entries are weak while inbound tagsets retain sessions. Weak locks outlive the pending mutex; teardown regression retains lost-reply controls. Historical RT-031 leak attribution remains unresolved.
- [ ] **[CONT-040]** Bound interested upload peers with native fair slots.
  - Priority P1; Status Partially implemented / static; Pending CI compilation; Pending CI tests. Eight grants rotate on the first service event after 30 seconds; immediate vacancies, stop/reset, choke-before-grant and once-only Fast rejection preserve physical read quotas. Scheduler/ledger regressions prepared. Java bandwidth/reciprocity ranking, exact-period scheduling, endgame and live exchange remain pending.
- [ ] **[CONT-041]** Revoke Android dialog authority across view/session changes.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Administrative, address-book, settings and torrent forms capture view authority before showing, revoke before teardown and recheck admission at clicks. Torrent forms capture session identity and retain bounded nesting. JVM/device regressions prepared; device/toolchain validation remains pending.
- [ ] **[CONT-042]** Explain rejected registration names without echoing input.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. Shared typed grammar covers DEL/backslash/empty/255-byte limits before key input. Four CLI paths and accepted boundary regressions plus negative source contract prepared; TOOL-019 no longer leaves rejection categories undocumented.
- [ ] **[CONT-043]** Adapt upstream RPC severity without retaining names.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. New upstream change 328a5694 and merge 4885bedf are classified; native duplicate warning is operand-free, absent browser path hunk omitted. Java remains pinned at 2.14.0; no live interoperability claim.
- [ ] **[CONT-044]** Review Activity-owned confirmation authority separately.
  - Priority P2; Status Implemented / static; Pending CI compilation; Pending CI tests. Activity foreground/session tickets revoke on replacement, dismissal, stop, destruction and service transitions. One-shot consumption precedes action; reentrant cleanup cannot reopen authority. JVM and harmless device controls are prepared. Permission/autostart policy is preserved; Fragment and Activity ownership remain separate.

## Complete Python-to-Perl validator migration

- [ ] **[PERL-010]** Replace the formerly exempt validator and black-box suite.
  - Priority P1; Status Implemented / static; Pending CI tests. Core-only Perl entry point/TOML module and Test::More suite implement CLI, typed configuration, Git scope, AK001-AK006/AKX001, JSON/text and exits. Original sources retired after static equivalence/security review and a passing real-worktree structural check. Syntax, semantic, performance and platform runs remain pending; historical Python results are not Perl evidence. Documented hardening corrects LF/bool types, bounds invalid nesting and prevents Git helper execution.
- [ ] **[PERL-011]** Remove interpreter consumers and close inventory exceptions.
  - Priority P1; Status Implemented / static; Pending CI tests. Maintenance PR and manual validation lanes, explicit CMake syntax/critic/CTest inventories, zero-exception portability scan, AGENTS/Skills and developer docs use Perl. Final whole-tree source/shebang/embedded/dependency audit found no maintained Python source or active interpreter consumer. Historical references, negative guard patterns and optional external MkDocs publication are documented. No build or test execution locally.

## Shell embedding and Make recipe refactoring

- [ ] **[SHELL-001]** Remove inline interpreters from executable host files and examples.
  - Priority P1; Status Implemented / static; Pending CI tests. Three active calls and three documentation expressions replaced/removed; named-file Perl syntax checks retained. Corpus/SAM helpers and executable fixtures are standalone core-Perl files, with resource/privacy bounds and prepared regressions. No Python dependency added.
- [ ] **[SHELL-002]** Delegate Make control flow while preserving framework authority.
  - Priority P1; Status Implemented / static; Pending CI tests. Four Makefiles delegate to Shell drivers, tests shim remains simple. Quoted argv, phony prerequisites, flags, prefix/staging and framework INSTALL commands preserved. Physical cleanup aliases refused. Mock regressions prepared; no local Make/build/package execution.
- [ ] **[SHELL-003]** Pin source policy, inventories and manual validation.
  - Priority P1; Status Implemented / static; Pending CI tests. New compile-free scanner, negative fixtures, explicit CMake syntax/critic/test lists and manual workflow registration cover combined switches/stdin/Make variables/docs fences. Dynamic command construction remains a manual-review boundary. Shell syntax/style and final consistency outcomes are recorded in PROGRESS.md; no suite result claimed.

## Publication review

- [ ] **[AUDIT-20261105-001]** Validate CE-076 and CW-020/021 corrections.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. EdDSA test extents now qualify crypto constants; MSVC closure/cleanup shadowing is removed; Android wrapper declares its project and obsolete Boost hints are removed from both lanes. Exact eight-run SHA/job evidence is in docs/ci/COMPILATION-ERRORS.md; successful siblings do not validate local changes.
- [ ] **[AUDIT-20261105-002]** Resolve Windows heap corruption and startup evidence gaps.
  - Priority P1; Status Correction pending. RT-032/TF-046 recurs at 01960093; exact artifact output is empty. Prepared constant phase markers and dispatched published PageHeap run 42061501515. Supervisor capability skip is not a pass. Independent accepted-handle/deadline defects are corrected statically with malformed-hello re-arm regression; Windows runtime validation remains pending.
- [ ] **[AUDIT-20261105-003]** Validate preventive concurrency and entropy fixes.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. RT-034/035 cover synchronous stream result publication and own-executor rejection, atomic address-book flag, stop-aware reseed waiting and fail-closed DHT identity publication. New stream regression, existing lifecycle tests and negative source contracts are wired into manual CI. Unchecked TunnelConfig entropy remains a separate pending investigation.
- [ ] **[AUDIT-20261105-004]** Validate complete tool manual payload and sanitizer evidence.
  - Priority P1; Status Implemented / static; Pending CI tests. Fifteen command manuals share one reference; CMake, Debian, both RPM manifests, install tests and smoke checks agree. Canonical changelog resolves CW-022. Sanitizer logs retain configure/build stderr before CTest, with negative workflow fixtures. No local package/tool/test execution; external action/debugedit/autopkgtest warnings remain open.

- [ ] **[CI-CLEAN-001]** Revalidate CE-074/075 and CW-016/017 on corrected source.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Reused the publication weak owner, corrected I2CP indentation, followed extracted OpenBSD installer authority and selected explicit standalone CMake policies. Exact evidence is in docs/ci/COMPILATION-ERRORS.md and COMPILATION-WARNINGS.md. Early failures prevent clean-matrix, sanitizer, Android/JNI or MSVC claims.
- [ ] **[CI-CLEAN-002]** Preserve early compiler evidence and exercise strict diagnostics.
  - Priority P1; Status Implemented / static; Pending CI compilation; Pending CI tests. Linux OpenSSL retains configure/build stderr and probe evidence with failure propagation. Negative workflow fixtures prepared. Target-scoped warnings-as-errors defaults OFF; both OpenSSL dispatches expose the opt-in. No local builds or tests.
- [ ] **[CI-CLEAN-003]** Resolve remaining evidence and platform gaps.
  - Priority P1; Status Pending. History contains 255 runs; three old log requests have retention gaps. External action/runtime/package deprecations and historical sanitizer findings remain open. Preventive Windows review found mixed UTF-8 argv/ACP filesystem origins in FS.cpp; normalize the complete path contract with Windows regressions before changing it. This is a static functional finding, not a compiler diagnostic.
- [ ] **[CI-CLEAN-004]** Complete unchecked provider-failure propagation.
  - Priority P1; Status Partially implemented / static; Pending CI tests. SSU2 generators now return failure sentinels before caching; Retry, optional NewToken and accepted relay paths suppress token use on failure. Focused compile-free source contracts pin generators and all consumers. Equivalent unchecked initialization remains in TunnelConfig and the DHT node ID constructor; inspect their complete construction/async failure contracts before changing them. These are static security findings, not observed compiler warnings.

- [ ] **[PUB-001]** Validate the signed continuation on its published revision.
  - Priority P1; Status Pending CI compilation; Pending CI tests. Explicit authorization covers the reviewed signed commits and a normal push to main. Static checks passed; source-review corrections preserve platform-capability and Android label-association accuracy. Publishing or signing is not build/test evidence. Existing unresolved CI findings remain open until the exact new revision runs in the applicable manual lanes.

## 2026-11-07 audit follow-up

| ID | State | Remaining work |
|---|---|---|
| CI-NOV07-01 | Implemented / static | CE-078/079, CW-023/024, TF-075/076/077/078 corrections; Pending CI compilation and Pending CI tests |
| SEC-NOV07-01 | Implemented / static | RT-038/039/040/041 regressions prepared; run exact corrected revision in manual CI |
| CI-NOV07-02 | In progress | Retrieve PageHeap 42407544860; resolve RT-032 and MinGW startup timeout using exact diagnostics |
| CI-NOV07-03 | Pending | Restore sanitizer execution after CE-078, revisit RT-027/031, add explicit OpenSSL 4.0.x coverage alongside observed 4.1.0 |
| ANDROID-NOV07-01 | Partially implemented / static | Two compat-drawable findings corrected; 17 Lint findings and API 29 device validation remain pending |

## Post-publication audit follow-up

| ID | State | Remaining work |
|---|---|---|
| SEC-NOV07-02 | Validated by CI | RT-032 process-exit regression passes MSVC, OpenBSD and the three sanitizer lanes on 8ffd1ad8; this does not resolve the separate MinGW informational timeout |
| TEST-NOV07-01 | Implemented / static | RT-042/043 fixture lifetime/draining and TF-079/080 portability/IPC controls; Pending CI tests |
| SEC-NOV07-03 | Implemented / static | RT-045 transport proxy-operand redaction and negative source contract; Pending CI tests |
| CI-NOV07-04 | In progress | Focused instrumented OpenSSL run 42422405960 passes on 9f5320b2; full TSan matrix integration and macro guard remain Pending CI tests |
| CI-NOV07-05 | Pending | Investigate MinGW pre-output version hang / worker DLL initialization separately; preserve OpenBSD broker and API 29 UI capability gaps |

CI-NOV07-01/03 follow-up: published 68c16e10 resolves the missing-header
blocker and restores sanitizer execution. The complete matrix still fails
through the independent issues above; no current local correction is validated.

Native Perl follow-up:

| ID | State | Remaining work |
|---|---|---|
| PERL-NOV07-01 | Implemented / static | TF-082 raw fixture bytes and TF-083 narrow symlink capability handling; Pending CI tests |
| PERL-NOV07-02 | Blocked | TF-083 native Win32 Unicode path/process bridge needs lossless round-trip implementation; test remains enabled with bounded diagnostics |

## 2026-11-08 retrospective and preventive audit

| ID | State | Remaining work |
|---|---|---|
| CI-NOV08-01 | Implemented / static | Shared instrumented OpenSSL action, upstream macro guard and full TSan dependency wiring; Pending CI compilation and Pending CI tests |
| TEST-NOV08-01 | Implemented / static | TF-084 unknown-opcode fixture now follows the protocol registry; run full IPC regression in manual CI |
| SEC-NOV08-01 | Implemented / static | RT-047/048 checked randomness, cleansing, handshake/build rollback and publication barriers; focused regressions prepared, Pending CI tests |
| TORRENT-NOV08-01 | Implemented / static | RT-046/049 typed metainfo, tracker and BEP 10 transactions plus peer-ID failure controls; Pending CI tests |
| WIN-NOV08-01 | Blocked | Unicode Git/native path bridge and worker 0xC0000142 attribution remain unresolved; parent-only diagnostics must not disclose bootstrap credentials |

The 292-run snapshot contains 56 SHAs, 189 failures, 63 cancellations and
40 successes. Results belong to their exact revisions, not this worktree.
The earlier RT-042/043 fixture regressions pass the executed sanitizer lanes;
full lanes still fail for independent IPC/provider findings. Android retains
17 Lint findings and an unexecuted API 29 device lane. Explicit OpenSSL 4.0.x
coverage and historical retention gaps remain open.

## 2026-11-08 executed continuation and next corrections

| ID | State | Remaining work |
|---|---|---|
| CI-NOV08B-01 | Validated by CI | Instrumented dependency and macro patch execute in full TSan and focused c115d386 runs; full suite still fails three independent tests |
| CLI-NOV08B-01 | Implemented / static | RT-051 keygen generation refusal and all RSA aliases; Pending CI tests |
| IPC-NOV08B-01 | Implemented / static | RT-052/054 EOF, authentication before refusals and shared absolute deadlines; Pending CI tests |
| CRYPTO-NOV08B-01 | Implemented / static | RT-053 Retry full-grammar prevalidation and late token publication; Pending CI tests |
| TORRENT-NOV08B-01 | Implemented / static | TF-087 fixture correction and RT-055 compact peer framing in both tracker consumers; Pending CI tests |
| TUNNEL-NOV08B-01 | Implemented / static | RT-056 attempt-qualified rollback/drop and deterministic reuse regression; Pending CI tests |
| BUILD-NOV08B-01 | Implemented / static | CW-026 shared Release assertion setup and selected MSVC regression; Pending CI compilation and Pending CI tests |
| ANDROID-NOV08B-01 | Implemented / static | Wide-layout NestedWeights correction preserves colors/IDs; Pending CI tests and device review; 16 other Lint findings remain |

The new snapshot is 302 runs / 57 SHAs. Exact c115d386 sanitizer lanes pass
RNG, metainfo, verify-parity, profile lifetime and registry tests without a
sanitizer report; no result validates later local corrections. The unknown
IPC opcode control now passes before the separate EOF failure. Windows
Unicode/startup, pre-auth worker 0xC0000142, API 29/device and OpenBSD sandbox
capability gaps remain unresolved. Explicit OpenSSL 4.0.x is still uncovered.

## 2026-11-08 four-language presentation continuation

| ID | State | Remaining validation |
|---|---|---|
| I18N-NOV08-01 | Implemented / static | Atomic locale snapshots, POSIX tags, script fallback and signed plurals; Pending CI compilation and Pending CI tests |
| I18N-NOV08-02 | Implemented / static | 628 native keys / 14 plural groups, explicit label boundaries and wrapped help; Pending CI tests and terminal review |
| I18N-NOV08-03 | Implemented / static | Whole-scalar deletion, bounded UTF-8 input and combining marks at exact column limits; Pending CI tests on ncursesw and Windows |
| ANDROID-I18N-NOV08-01 | Implemented / static | 34 new resource keys per locale, known-state/error presentation, Unicode caps and per-app notification/tile context; Pending CI compilation and Pending CI tests |
| I18N-NOV08-04 | Validated by CI on `79cf34a95` (historical evidence); current audit edits Pending CI tests | Ordered printf/escaped-percent validation, duplicate plurals, multibyte separators and trusted-table harvesting; checker regressions passed in the `79cf34a95` static/CTest matrix |

English fallback and raw unknown/user/protocol values remain explicit.
Static catalog checks do not validate translated layouts, Activity recreation,
TalkBack, notification/tile refresh or grapheme rendering on real terminals.
The existing manual native/sanitizer and Android JVM/device lanes own those
checks; this worktree has not been published or exercised by CI.

## 2026-11-08 executed `6390fdea` continuation

| ID | State | Remaining validation or work |
|---|---|---|
| IPC-NOV08C-01 | Implemented / static | RT-063 send-first deadline correction and saturation/drain controls; Pending CI compilation and Pending CI tests on Linux/OpenBSD |
| PERL-NOV08C-01 | Implemented / static | TF-093 top-level Test::More discovery and TF-094 trusted-source native path identity; Pending CI tests on POSIX and native Windows |
| ANDROID-NOV08C-01 | Implemented / static | CW-003 two Overdraw fixes with night/width UI regression; Pending CI compilation, Lint and device tests; fourteen other Lint findings remain Correction pending |
| CLIENT-NOV08C-01 | Pending | Serialize HTTP/SOCKS completion writes, cancellation and forwarder admission with I2PService shutdown before replacing synchronous sends |
| CI-NOV08C-01 | Blocked | Optional x64/UI, Critic and skipped worker paths lack new execution; OpenSSL 4.0.x lane remains absent; current local corrections are unpublished |

Named 6390fdea test results do not resolve all historical hypotheses. Windows
Unicode/version and pre-authentication 0xC0000142 remain open, with no new
PageHeap stack. Source-only checks do not validate local runtime corrections.

Torrent follow-up: TORRENT-NOV08C-01 is Implemented / static: RT-064 weak,
generation-qualified inbound accept authority and synchronous stop/publication
barriers; Pending CI compilation and Pending CI tests.

## Integral continuation after `6390fdea` (Implemented / static)

| ID | State | Work and remaining validation |
|---|---|---|
| CONT-045 | Implemented / static | Generation/per-wait readiness transactions, detached callbacks, bounded admission and weak destination/executor ownership; seven prepared controls; Pending CI compilation and Pending CI tests |
| CONT-046 | Implemented / static | Absolute Channel transaction APIs and timed storage-supervisor admission/send/stale-drain budget; Pending CI compilation and Pending CI tests on Linux/OpenBSD |
| CONT-047 | Implemented / static | Four selected upstream adaptations: transient destination cache, ECIES LS1 rejection, alphabet spans and initial discovery; exact 18-commit classification in docs/upstream-sync.md; Pending CI compilation and Pending CI tests |
| CONT-048 | Implemented / static | Fixed-extent alphabet views and span-based HashedStorage consumers; existing Base64/persistence regressions extended, consumers must rebuild together |
| CONT-049 | Implemented / static | Initial tracker/DHT submission waits for current durable state, file preparation and resume verification; policy/coalesced-write controls prepared; live exchange remains Pending |

CONT-044 now has thirteen JVM and three Activity/device confirmation controls.
The 2.14.1 stable tag is verified separately from historical 2.14.0/2.13.0
fixtures; a full new-release source audit and live differential remain Pending.
Do not repeat durable magnet or eight-slot implementation from stale summary
rows: CONT-017/040 already provide them, with advanced shaping/ranking open.

Remaining structural work includes full I2PService handler admission and
HTTP/SOCKS handoff against shutdown, POSIX ChildProcess shutdown's composed
relative waits, coordinated typed filesystem APIs, periodic torrent interest
refresh and the previously recorded Windows/Android/quality coverage gaps.
No new CI execution contains these local changes; no commits or push made.

## CI audit after 6fbe50c1

| ID | State | Scope and remaining work |
|---|---|---|
| AUDIT-6FBE-01 | Validated by CI | Published Linux/OpenBSD/CLANG64/sanitizer/fuzz suites; exact 535-run metadata and ten-run/job inventory in docs/ci/TEST-FAILURES.md; skipped UI/Perl and live Java differentials remain open |
| AUDIT-6FBE-02 | Implemented / static | TF-111 typed exception provenance and negative controls; Pending CI compilation and Pending CI tests on MSVC |
| AUDIT-6FBE-03 | Implemented / static | RT-110 Streaming admission/saved-drain/control ownership; new target; Pending CI compilation and Pending CI tests; send-state rollback and other strong timer cycles remain open |
| AUDIT-6FBE-04 | Implemented / static | RT-111 ratchet exception transactions; new target; Pending CI compilation and Pending CI tests; ordinary void-HKDF provider failure remains open |
| AUDIT-6FBE-05 | Implemented / static | RT-112 tracker/DHT multi-index admission; new target; Pending CI compilation and Pending CI tests |
| AUDIT-6FBE-06 | Implemented / static | RT-113 SAF handle unwind ownership/source guard; Pending CI compilation and Pending CI tests/device failure injection |
| AUDIT-6FBE-07 | Correction pending | RT-087 exact loader image/probe evidence still does not identify first failing initializer; retain containment and collect bounded nonsecret evidence |

Android 179 JVM tests pass on the published SHA, but ChromeOS/Kotlin warnings,
API29 device evidence, older compiler/OpenSSL4.0.x floor and skipped quality
lanes remain open. Corrections require CI on their published revision; the
audit runs above predate them.

## Audit continuation after 0b882952

| ID | State | Work and remaining evidence |
|---|---|---|
| AUDIT-0B88-01 | Validated by CI | Published 0b882952 TF-111 and RT-110/111/112 native controls pass executed Linux/OpenBSD/CLANG64/MSVC/sanitizer lanes; exact selected/pass/skip counts in docs/ci/TEST-FAILURES.md |
| AUDIT-0B88-02 | Implemented / static | CW-035 MSVC binding shadow correction; Pending CI compilation and Pending CI tests |
| AUDIT-0B88-03 | Implemented / static | RT-114 pre-SYN batch ownership/expiry identity and new destination regression; Pending CI compilation and Pending CI tests; public Start/Stop lifecycle residual open |
| AUDIT-0B88-04 | Implemented / static | RT-115 receive-tag publication and ElGamal confirmation staging, dedicated regression; Pending CI compilation and Pending CI tests; ordinary void-HKDF failure and capacity eviction separate |
| AUDIT-0B88-05 | Implemented / static | RT-116 tracker reference/membership and torrent hash/ID rollback; extended admission regression; Pending CI compilation and Pending CI tests; external side effects not rolled back |
| AUDIT-0B88-06 | Implemented / static | RT-117 exact-session Java SAF admission cleanup including late completion and fallback close; eight JVM controls prepared; Pending CI compilation and Pending CI tests/device races |
| AUDIT-0B88-07 | Correction pending | RT-087 first failing Windows loader operation remains unknown despite exact-image armed probe; preserve containment |
| AUDIT-0B88-08 | Pending CI tests | CI-NOV19-APT prevented Doxygen/service contracts/install matrix from running; no source cause established, no retries or coverage reduction added |

Historical retrieval accounts for all 545 accessible metadata records: 542 full
logs, one partial and two canceled runs without accessible job logs. Five job
404s remain explicit evidence gaps. Current Android ChromeOS/Kotlin warnings,
optional UI/Perl, root-runner capability skips, live Java differential and old
toolchain/OpenSSL4.0.x floor evidence remain open. These corrections require
manual CI on their published revision; the audit did not dispatch workflows.

AUDIT-4E52-05 / RT-119: rollback peer dial reservations when completion
allocation fails; extended test-torrents-admission prepared. Implemented /
static; Pending CI compilation; Pending CI tests.


## c9e81108 audit follow-up

TF-115 tracks the readiness fixture deadline sentinel correction. Pending
CI tests. The exact published batch passed five workflows. RT-087 remains
open after matching KERNELBASE symbol loading. See
[the test inventory](../audits/ci/TEST-FAILURES.md) for history and job coverage.

## Android release signing

The local identity and restored encrypted backup were verified. GitHub's
main-only release environment is provisioned. The isolated workflow and
`dev.uhden.i2pd` package change await the first published signing run and
Developer Console registration. See [Android release signing](../../docs/android-release-signing.md).

## Published a5ebd51d CI follow-up

TF-115: Validated by CI on the native lanes that ran it. RT-087 remains
CI failure; the exact artifact identifies the KERNELBASE attach phase,
with the underlying condition unresolved. RP-A5-01 and RP-A5-02:
Implemented / static; Pending CI tests. Android signing and API 29 device
validation remain pending. OpenBSD identity and credentials need a non-root
lane; storage remains blocked on exec-free provisioning. See
[CI test outcomes](../audits/ci/TEST-FAILURES.md#a5ebd51d-batch-outcomes).

## 7f563d3a manual CI follow-up

RT-7F-01 and CE-7F-01: bounded emulator diagnostics and documentation tool
setup are Implemented / static; Pending CI tests. Emulator startup and
RT-087 initializer attribution remain open. The optional Perl quality lane
still fails TF-066; newline-delimited diagnostics are prepared.
See [the batch outcome](../audits/ci/TEST-FAILURES.md#7f563d3a-manual-batch).

Android cancellation evidence confirms ADB discovery exit 124 and an
independent logcat stall. The startup liveness and serial guard and the
Javadoc empty-input regression are Implemented / static; Pending CI tests.

## 36ae883e manual CI follow-up

CE-7F-01 and the Windows diagnostic classification are Validated by CI.
RT-087 remains CI failure. RT-36-01, CW-36-01 and the TF-066 catalog-checker
increment are Implemented / static; Pending CI tests. API 29 instrumentation,
Perl quality and full Windows worker initialization remain open.
See [batch outcomes](../audits/ci/TEST-FAILURES.md#36ae883e-manual-batch).

## 38a3debd manual CI follow-up

AVD discovery and the Gradle property migration are Validated by CI.
RT-38-01 KVM preflight and the TF-066 printf checker increment are
Implemented / static; Pending CI tests. RT-087 remains CI failure.
See [batch outcomes](../audits/ci/TEST-FAILURES.md#38a3debd-manual-batch).

## Approved architecture audit implementation

- P01: Implemented / static. Pending CI compilation and provider/vector
  tests for fallible HKDF and Noise state publication.
- P02/P11: Implemented / static for the RPC handoff, capability reporting
  and atomic tracker admission. Pending CI tests for pre-admission expiry,
  invalid URLs and registry-capacity refusal.
- P03: CI failure. RT-087 still needs attributable Windows initializer
  evidence. Keep the contained diagnostic and sandbox boundary.
- P04: Partially implemented / static. Deferred verification and resume
  cleanup check the live torrent instance. Existing-file observations
  and the resume bitfield publish together before verification. File and
  backend preparation still need a disk plan for both add paths.
- P05: Pending. Design a broker creation transaction with owner/generation
  binding, bounded result chunks and distinct provider/no-progress and
  total hashing deadlines.
- P06/P08: Implemented / static. Pending CI tests for the OpenBSD non-root
  credential lane, JNI headers and the CheckJNI device lane.
- P07: Partially implemented / static. Core write migration inventory
  prepared; worker operations and platform enforcement remain pending.
- P09/P10: Partially implemented / static. Build input records and Android
  release manifest prepared. Debian and static package checksums and run
  records are prepared. The opt-in GCC 13 and Clang 17/system OpenSSL 3.0 matrix
  awaits CI tests. The exact lower-bound matrix and independent
  attestations remain pending.
- P12: Pending. Compare repeatable owner-thread costs and queue occupancy
  before changing the scheduling or snapshot contract.
- P13: Partially implemented / static. Perl diagnostic artifacts and
  contributor discovery prepared. Private reporting remains disabled
  in GitHub and needs a maintainer-selected reporting channel.
- P14: Partially implemented / static. Prepared Android and shared
  terminal fixtures. Pending CI tests and physical accessibility review.
- P15: Partially implemented / static. Reference and historical-vector
  provenance checks hardened. Full differential and live-peer evidence
  remains pending for the pinned I2P Java reference.

## 076ddcb7 manual CI follow-up

CE-076-01 and TF-076-01..03 corrections are Implemented / static; Pending
CI tests. RT-076-01 fixes JNI conversion member lifetime and bounds the UI
phase; exact completion evidence remains pending. RT-087 remains CI
failure. See [batch outcomes](../audits/ci/TEST-FAILURES.md#076ddcb7-manual-batch).

## 48680786 manual CI follow-up

The [exact batch](../audits/ci/TEST-FAILURES.md#48680786-manual-batch) supplies
native build, sanitizer, fuzz and packaging evidence. MSVC startup (RT-087),
Android API 29 and optional Perl quality remain CI failure. Perl capture
corrections are Implemented / static and Pending CI tests.
Android catalog and instrumentation fixture corrections and the OpenBSD
credential coverage correction are Implemented / static and Pending CI
tests. SAF broker retirement and cancellation authority remain Correction
pending. Investigate Windows startup without expanding worker privileges.

## 029ffd46 CI follow-up

The common locale fixture failures (TF-029-01) are Implemented / static
and Pending CI tests. API 29 dependency resolution (TF-029-02) blocked
device evidence. Windows startup RT-087 still reports CI failure, and
the optional Perl profile has no new execution evidence.
[Batch inventory](../audits/ci/TEST-FAILURES.md#029ffd46-manual-batch)

SAF v3 control endpoint and independent Linux/OpenBSD/Perl diagnostic
phases are Implemented / static and Pending CI tests. Real Binder
retirement/death/rebind and stale endpoint cases are prepared. Positive
cross-process provider cancellation remains Pending. Android API 29
dependency caching is broadened only for the matching Gradle inputs.

## 652024d2 CI follow-up

TF-029-01 and the distinct OpenBSD credential probes are Validated by CI.
Android API 29 validated SAF retirement/death/rebind and stale endpoint
refusal. Positive cross-process provider cancellation remains Pending.
RT-087 and the full Perl::Critic profile remain CI failure. Local focused
Perl corrections and preventive diagnostics are Pending CI tests.
[Batch inventory](../audits/ci/TEST-FAILURES.md#652024d2-manual-batch)

The Android handshake death fence and deadline review and Debian
debug-symbol artifact collection are Implemented / static and
Pending CI tests.

Remote LeaseSet expiry and refresh publication (RT-652-01) are
Implemented / static with a focused replacement regression and a
source-order check. Pending CI compilation and Pending CI tests.

## aa78fa46 CI follow-up

The LeaseSet expiry/replacement regression and Android Binder recovery
are Validated by CI on the published revision. Active-provider SAF
cancellation across processes remains Pending. RT-087 and the complete
Perl::Critic profile remain CI failure. Focused Perl fixture cleanup
and the SAF interruption-path correction are Implemented / static,
Pending CI tests.
[Exact batch](../audits/ci/TEST-FAILURES.md#aa78fa46-manual-batch)

Debian's per-image DWZ mitigation for CW-029-01 is Implemented / static
and Pending CI tests. Keep per-image debug information, check both
archives and compare their size after the next package build.

LeaseSet timeout and drop callback authority (RT-AA78-01) is
Implemented / static, Pending CI compilation and Pending CI tests.

## Windows manual distribution

| ID | State | Remaining work |
|---|---|---|
| DOC-WIN-001 | Implemented / static | Pending CI tests for CHM generation, rejection controls and Windows packaging. Confirm viewer navigation, keyword index and full-text search on Windows 10 and 11. |

## 58652c91 manual CI follow-up

| ID | State | Remaining work |
|---|---|---|
| CI-586-01 | Implemented / static | Pending CI tests for opt-in strict Windows and OpenBSD builds and the local Perl profile cleanup. |
| CI-586-02 | In progress | Resolve TF-586-01 / RT-586-01 Android retirement and RT-087 MSVC setup using exact evidence. |

## 2d04e42e manual CI follow-up

| ID | State | Remaining work |
|---|---|---|
| CI-2D04-01 | Validated by CI | Doxygen, Perl inventories and SAF death observation passed on 49aee384. CHM archive verification passed on ffc93c2e (CI-49AE-01). |
| CI-2D04-02 | Validated by CI | RT-087 comparison captured both exits under identical containment on 49aee384. Production handshake validation continues under CI-49AE-02. |

## 49aee384 follow-up

| ID | State | Acceptance |
|---|---|---|
| CI-49AE-01 | Validated by CI | Generate the Windows manual after CW-49AE-01 and verify its archive and references. |
| CI-49AE-02 | Validated by CI | Exercise the corrected production worker launch through authentication and shutdown on MSVC. |
| CI-49AE-03 | Validated by CI | Verify X25519 export failure handling, strict child-result checks, sanitizer report classification and Android JUnit report controls. |
| CI-49AE-04 | Validated by CI | Confirm the peer/RPC availability rule, persisted resume claims and deferred HAVE regression. |

## ffc93c2e preventive follow-up

| ID | State | Acceptance |
|---|---|---|
| CI-FFC9-01 | Pending CI tests | Verify strict OpenBSD Make forwarding and retained log, per-image PageHeap arming and required Android SAF case outcomes. |
| RT-FFC9-01 | Pending CI tests | Verify upload admission preserves a partially downloaded torrent piece. |

## GitHub security integration (2026-12-19, static)

| ID | State | Acceptance |
|---|---|---|
| GOV-010 | Implemented / static; Pending CI tests | **Scope:** `.github/SECURITY.md`, issue config, manual-only dependency review, Dependabot ecosystems/cooldown, secret-ignore hygiene, workflow hardening and documentation/runbooks. **Files:** `.github/SECURITY.md`, `.github/ISSUE_TEMPLATE/config.yml`, `.github/dependabot.yml`, `.github/workflows/security.yml`, workflow hardening edits, `docs/security/vulnerability-management.md`, `docs/security/github-security.md`, `tests/check-security-integration.cmake` and synchronized docs/skills/tracking. **Validation:** local static checks passed (`git diff --check`, `yamllint`, `actionlint`, `zizmor` regular/pedantic/auditor, `check-workflows.pl`, `check-shell-policy.pl`, doc link/nav, branding, security/legal/build/skill/agent contracts). Remote follow-up implemented statically and administratively: Security Policy recognized, Dependabot update runs/PRs observed, CodeQL default setup retained with five languages including `ruby`, Actions SHA pinning required, active main ruleset blocks deletion/non-fast-forward, optional secret-scanning extras remained plan-gated, and Security workflow now includes asynchronous SPDX SBOM export. The initial Dependabot updates were merged and the vcpkg `VCPKG_COMMIT` pin was synchronized with the new baseline. **Pending:** manual workflow results on the merged revision, and optional secret-scanning UI activation if the plan changes. No advisory/CVE was published. |

## December 21 parity follow-up

[Approved register](../audits/feature-parity/FEATURE-PARITY.md#december-21-follow-up-approval)
covers PROP-003, PROP-005, PROP-006, PROP-007, PROP-008, PROP-009, PROP-010, PROP-012, PROP-108, PROP-109, PROP-302, PROP-304, PROP-401, PROP-402, PROP-403, PROP-404, PROP-405, PROP-406, PROP-407, PROP-408, PROP-409, PROP-410, PROP-411, PROP-412, PROP-413, PROP-414, PROP-415, PROP-416, PROP-417, PROP-418, PROP-419, PROP-420, PROP-421, PROP-501, PROP-502, PROP-503, PROP-504, PROP-505, PROP-506, PROP-507, PROP-508, PROP-509, PROP-510, PROP-602, PROP-603, PROP-604, PROP-605, PROP-606, PROP-607, PROP-701,
PROP-801..819, PROP-901..926, PROP-1001..1021 and PROP-1101..1104.
Pending. Track each incremental requirement independently from previously delivered behavior.

### Follow-up integration checkpoints

All 120 IDs have an implementation entry in [progress](PROGRESS.md).
The entries describe code coverage, not acceptance. Keep the following
boundaries open alongside the individual outstanding columns.

- PROP-302 — Partially implemented / static. Exercise full socket
  handshakes and peer ratchet routing separately from the CI adapters.
- PROP-503, PROP-504, PROP-509, PROP-510 — Pending CI compilation and
  Pending CI tests for the latest platform changes. Global removal of
  direct network and write authority remains separate implementation work.
- PROP-1007 — Pending CI tests. Verify file identity conflicts, provider
  generation changes and preservation of unrelated files.
- PROP-904, PROP-909, PROP-1005, PROP-1006 — Pending CI tests for
  service profile and torrent policy editing on both native interfaces.

## 826f9b268 manual CI follow-up (2026-12-22, static)

| ID | State | Acceptance |
|---|---|---|
| BUILD-038 | Implemented / static; Pending CI compilation; Pending CI tests | Correct the `826f9b268` failures: base LeaseSet `IsPublic()` and protected lease clearing, SAM service reference, `${PROJECT_ROOT}` for the root i18n fixture, and workflow-checker fixture quoting/marker/restoration. Re-run all affected manual workflows on the published correction. |
| CI-826F-01 | Implemented / static; Pending CI tests | Verify `tools/tests/maintenance-checkers.t`, `perl-portability.t`, static guard steps and downstream package/container jobs no longer stop before compilation or packaging. |
| CI-826F-02 | Pending CI compilation; Pending CI tests | Resolve any later compile/test/runtime diagnostics exposed once `LeaseSet.cpp`, `LeaseSet.h`, `NetDb.cpp` and `SAM.cpp` compile in Linux, Android, OpenBSD, Windows, OS/language guards, sanitizer, fuzzer and packaging lanes. |
| CI-826F-03 | Implemented / static; Pending CI compilation; Pending CI tests | Correct the additional MSVC findings: `sock.async_read_some` in `Reseed.cpp`, mutable `identityLen` in `RouterInfo.cpp`, and protected `CloneAddresses`/`InstallAddresses` for `LocalRouterInfo`. |
| CI-826F-04 | Implemented / static; Pending CI tests | Verify the Android JUnit checker accepts per-class unit/device XML reports and `DisplayTextTest` matches the sanitizer's preserved character. |

## 1d89d784d manual CI follow-up (2026-12-22)

| ID | State | Acceptance |
|---|---|---|
| BUILD-039 | Implemented / static, Pending CI compilation, Pending CI tests | Follow CI-826F-02 through proxy teardown, SAM overrides, mutable I2CP operations and HostLookup completion. Verify all native and package jobs in docs/ci/COMPILATION-ERRORS.md. |
| CI-1D89 | Implemented / static, Pending CI tests | Verify catalog literal matching, repeated tunnel retirement, I2CP destination identity and Android foreground service masks in the manual matrix. |

## December 22 continuation after cb8c32908

| ID | State | Acceptance |
|---|---|---|
| BUILD-040 | Implemented / static, Pending CI compilation, Pending CI tests | Follow BUILD-039 through typed terminal scalars, reduced TUI dispatch, SAM result construction and Android comment ratings. Recheck strict builds and API 29. |
| CI-CB8C | Implemented / static, Pending CI tests | Follow CI-1D89 through all 24 Perl::Critic findings, workflow policy mutations and per-command CTest checks. Run validation with perl_style enabled. |
| UPSTREAM-010 | Implemented / static, Pending CI compilation, Pending CI tests | Check bounded garlic FIFO, failed wake, stale turns, restart and benchmark address boundaries. |
| IPC-040 | Implemented / static, Pending CI compilation, Pending CI tests | Check canceled storage ID rejection, configuration sequence exhaustion and artifact retirement on POSIX workers. |
| TORRENT-040 | Implemented / static, Pending CI compilation, Pending CI tests | Recheck epoch-bound uploads across replacement, failure and cache recovery. |
| PROP-1213 follow-up | Implemented / static, Pending CI compilation, Pending CI tests | Verify asymmetric and partially initialized bandwidth reports against the Java 2.14.1 layout. |

## Manual CI follow-up on 138364f51

| ID | State | Acceptance |
|---|---|---|
| BUILD-041 | Implemented / static, Pending CI compilation | Compile the qualified NTCP2 fixture and independent targets on strict Linux, reduced Linux, OpenBSD and Windows. |
| NET-1383 | Implemented / static, Pending CI tests | Verify short, absent, valid and truncated SessionConfirmed Options with a nondefault snapshot. |
| CI-1383 | Implemented / static, Pending CI tests | Check Perl quality, JUnit operands, sanitizer image inventories and Ninja failure propagation. |
| IPC-1383 | Implemented / static, Pending CI tests | Reject cross-operation storage errors. Verify worker startup, channel retirement and later valid replies. |
| TUI-1383 | Implemented / static, Pending CI tests | Check administrative restart with a waiting caller and control-safe ncursesw output. |
| ANDROID-1383 | Validated by CI on 4984bc2bf; upgrade behavior pending | Android run 51176338356 passed arm64/x86_64 build, JVM unit tests, Lint and API 29 UI/instrumentation; signing was skipped and upgrade migration remains unvalidated. |

## Manual CI follow-up on 4984bc2bf (2026-12-22, static corrections)

| ID | State | Acceptance |
|---|---|---|
| BUILD-042 | Implemented / static; Pending CI compilation; Pending CI tests | Rebuild all native lanes after test namespace qualification, private-comment assertion repair, comment fixture order/hex escapes, `near` rename, MinGW connectivity enum selection, MSVC C4456 renames, GCC nonempty-vector guards and the bounds-first NTCP2 block reader. Run CTest/sanitizers. |
| CI-4984 | Implemented / static; Pending CI tests | Verify Perl::Critic naming, multiline sanitizer image parsing, FD/embedded redirection refusal, identity-step `set -euo pipefail`, resolved symbolizer path and no empty `LD_LIBRARY_PATH` segment; run workflow-static and maintenance fixtures. |
| IPC-4984 | Implemented / static; Pending CI compilation; Pending CI tests | Verify first-live `StorageRequestSequence::Cancel`, stale-ID violation budget in torrent/router workers, authorized flat DHT metadata removal, and descriptor-presence capture before close in storage/supervisor clients. |
| BUILD-4984 | Implemented / static; Pending CI compilation; Pending CI tests | Verify the combined OpenSSL link probe references all selected capabilities, installed package config requires `Boost::Container` when linked, assertion preservation covers helper executables, and the static RPM ships bundled notices. |
| ANDROID-4984 | Implemented / static; Pending CI tests | Current namespace documentation matches `dev.uhden.i2pd.router`; future Android runs must still confirm upgrade behavior and signing when enabled. |

## openi2pd 4.1.0 release preparation (2026-12-22, static)

| ID | State | Acceptance |
|---|---|---|
| REL-410 | Validated by CI | Version 4.1.0 metadata across `version.h`, Android versionName/versionCode (base 4010000; arm64 signed 4010003), workflows, checker, man pages, Debian/RPM/OpenBSD metadata and `i2pdctl`; 4.0.0 history and wire/persisted compatibility preserved. |
| REL-411 | Validated by CI | Complete release notes, CHANGELOG/ChangeLog, SECURITY policies, install/interoperability documentation and `docs/release/4.1.0-readiness.md`; updated with exact published evidence. |
| REL-412 | Validated by CI | Required manual matrix passed on `ebc9f39c1506e5052de67c0719190cdfd6dcc0fa`; annotated signed tag `v4.1.0` published with 24 verified assets and SHA256SUMS/SHA512SUMS; release URL recorded in readiness register. |
| REL-413 | Validated by CI | Post-4.0.0 stability corrections validated on the final matrix: Windows legacy-macro test locals, descriptor resets, stale-violation ordering, IPC/storage/descriptor hardening, OpenSSL link probe, Boost.Container discovery, helper assertions and bundled notices. |
| REL-414 | Validated by CI | Static audit gaps closed and validated: true OpenBSD `pledge_file` runtime subset/floor, isolated-log sink rejection, conditional process-creation barrier, reserve promotion accounting; installed package OpenSSL floor and imported-target probe; Windows manual inventory; static Debian DEP-5; universal Android check; tooling/man/documentation alignment. |
| REL-415 | Validated by CI | Pre-candidate failures corrected and validated: RouterInfo lock-before-reachability deadlock, legacy ratchet snapshot consumers, failed PeerTest/HolePunch retry guard, Linux stream-worker seccomp descriptor metadata, SAM/LeaseSet2/DSRM/IPC/worker fixtures, Asio timer sentinel and OpenBSD-portable Android denylist; all lanes green on final commit. |
| REL-416 | Validated by CI | Publication wording and `SHA256SUMS`/`SHA512SUMS` assembly reconciled; DHT/security/TUI/tool/documentation inventories and agent/skill guidance updated; post-publication evidence recorded in readiness register, PROGRESS, AGENTS and release skill. |

## Fedora, Atomic, SELinux and Homebrew packaging (2026-12-23, static)

| ID | State | Scope and acceptance |
|---|---|---|
| PKG-FED-01 | Implemented / static; Pending CI compilation; Pending CI tests | Modernize `contrib/rpm/i2pd.spec`, `i2pd-git.spec`, `contrib/rpm/source.sha256`/`README.md` and the static skel for Fedora 44/45/Rawhide and Atomic: `%cmake`/Ninja macros, source verification, `i2pd`/`i2pd-tui`/`i2pd-tools`/`i2pd-selinux`/`i2pd-doc` split, sysusers/tmpfiles, no `/var` payload, declarative systemd scriptlets and documented build commands. Validate build/payload/rpmlint in the manual Fedora container/Mock job and real service/upgrade/AVC/Atomic behavior in the Fedora Cloud and bootc VM jobs. |
| PKG-SEL-01 | Implemented / static; Pending CI compilation; Pending CI tests | Add the native `openi2pd` targeted policy (`contrib/selinux/openi2pd.{te,if,fc}`), per-role domains and port types, five booleans, `openi2pd_log_file_t` distinct from `openi2pd_log_t`, worker `/proc/self/attr/exec` transitions with `nnp_transition`, TUI/RPM integration, `tests/check-selinux-policy.cmake` and enforcing/custom-label/port documentation. Validate policy compilation in the manual Fedora job and enforcing/service/AVC/upgrade behavior in the real Fedora VM lanes; do not claim global privilege separation. |
| PKG-BREW-01 | Implemented / static; Pending CI tests | Add the Linux-only `contrib/homebrew/Formula/openi2pd.rb` and public tap `daviduhden/homebrew-openi2pd` (formula, README, manual workflows) with release-source SHA-256 pinning, Homebrew prefixes, declarative `post_install_steps`, `brew services` stop budget, source build, tests, audit and non-publishing bottle artifacts. Validate on the manual Linux/Homebrew formula workflow; macOS is unsupported and no bottles are published until validated. |
| CI-PKG-01 | Implemented / static; Pending CI tests | Add manual-only, SHA-pinned `rpm-distribution.yml`, `homebrew-formula.yml` and `packaging-metadata.yml` workflows plus `contrib/ci/fedora-{rpm-build,vm-test,atomic-vm-test}.sh` helpers and maintainer notes. Pre-release RPM CI builds a deterministic checkout archive with a temporary checksum manifest and never modifies `contrib/rpm/source.sha256`; metadata update only prepares a workspace patch. Run the manual lanes on the published revision before marking any packaging validation passed. |


## December 24 parity, audit and packaging continuation

| ID | State | Scope and acceptance |
|---|---|---|
| PROP-2003/2004 | Implemented / static; Pending CI compilation; Pending CI tests | RSA identity/signing and secret-blinded b33/AddressBook/SAM/I2CP/tools wiring; fresh RSA/I2CP vectors and manual CI pending. |
| PROP-2017/2020/2021 | Implemented / static; Pending CI compilation; Pending CI tests | I2PControl transactional runtime settings/restart, IDN Punycode and subscription fetch scheduling/backoff; verification in new focused tests pending CI. |
| PROP-2022/2029..2033/2035/2036/2038/2039/2041..2044 | Implemented / static; Pending CI compilation; Pending CI tests | Store-target filtering, tunnel admission, NTCP2/SSU2 bounds, SOCKS UDP, SAM FORWARD, Streaming/IRC, datagram ceiling and client defaults are implemented statically; manual lanes pending. |
| PROP-2037 | Implemented / static; Pending CI compilation; Pending CI tests | Plain hash HostLookup no longer auto-blinds and initial auth allowlist matches Java; HostLookup completion now uses the 15 s default (minus 500 ms above 1.5 s), cancels its timer on completion, distinguishes option lookup failure and suppresses stale replies (`PROP-2052`). |
| PROP-2040 | Superseded by 2026-12-25 static section below: Implemented / static; Pending CI compilation; Pending CI tests | Subscription cadence, comment parsing (`PROP-2051`), verified TLS 1.2+ fetching with system/optional bounded `certificates/ssl` anchors, SNI/hostname checks, max five I2P-only redirects without downgrade and original-identity metadata (`PROP-2040`) are implemented statically; no CRL processing and Java 2.14.1 itself does not verify `.i2p` HTTPS. Prepared tests: `test-addressbook-subscription-tls`, `test-addressbook-subscription-redirects`, `test-addressbook-subscription-cadence`. |
| PROP-2045 | Implemented / static; Pending CI compilation; Pending CI tests | NTP optional offset/rollover, ratchet ACK transaction/monotonic timeout/tag leaf lock, cleanup timer rearm, I2PControl staging/restart, auth-key fail-closed parsing, gid 0/value credentials and SELinux capability least privilege; sanitizer/manual CI pending. |
| SNARK-012 follow-up | Implemented / static; Pending CI compilation; Pending CI tests | UDP tracker connect queue, tracker peer formats, web-seed failover, comment discovery, DHT single announce, SUGGEST and tracker tier -1 are implemented statically; live tracker/peer validation pending. |
| PKG-DEC24 | Validated by CI on `79cf34a95` (historical evidence) | Debian/Ubuntu/Devuan, AppArmor/reproducibility, Arch/Artix, Fedora/Mock/SELinux, Homebrew and metadata runs on `79cf34a95` passed their default historical lanes; December 2026 packaging corrections in `AUDIT-DEC24-09` remain Implemented / static pending fresh CI. |
| BUILD-043 | Validated by CI on `79cf34a95` (historical evidence) | `e2bb96a45`/`fee503791` fixture/SAM/I2CP fixes were superseded by the final matrix; the later audit corrections remain Pending CI compilation and Pending CI tests. |
| CI-DEC24 | Validated by CI on `79cf34a95` (historical evidence); December 2026 follow-up Pending CI tests | Historical clean-group/Homebrew/dpkg lanes passed on `79cf34a95`; the Security dependency-review failure was a malformed 39-character SHA input, corrected by ref resolution in `AUDIT-DEC24-09`; verify new workflow/checker hardening in fresh manual runs. |

## Comprehensive CI, warning, runtime and regression audit (2026-12-24, static)

Audit scope: all 1,644 accessible GitHub Actions runs (2026-10-17 through
2026-12-24), full historical `docs/ci/*` inventories, every native/Android/
packaging/sanitizer log family and a preventive global source review by ten
specialist read-only subagents. Local worktree corrections below are
**Implemented / static**, **Pending CI compilation** and **Pending CI tests**;
the historical `79cf34a95` matrix was not warning-free and ran strict-warning
inputs off. No local compiler, CTest, sanitizer, fuzzer, Gradle, package,
validator or workflow was executed and no commit/push was made.

| ID | State | Scope and acceptance |
|---|---|---|
| AUDIT-DEC24-01 | Implemented / static; Pending CI compilation; Pending CI tests | Remove first-party warnings: dead `Timestamp.cpp:46` helper, unused SAM error-code locals, mixed I2CP enum/uint8 conditional, GCC range-insert warning in `test-rsa-identity.cpp`, GCC13 NTCP2 fixture allocation, Android divider `InconsistentLayout`; link `test-tools-getopt` to `i2pd_warnings`. Evidence `CW-DEC24-01..05`; `test-rsa-identity`, `test-ntcp2-session-confirmed-payload`, strict-warning lanes prepared. |
| AUDIT-DEC24-02 | Implemented / static; Pending CI compilation; Pending CI tests | I2CP type-4 HostLookup accepts valid RSA/P-521/long-key identities without fixed signing buffer; strict full-consumption HostLookup/DestLookup; atomic staged encryption-key preflight/install in CreateLeaseSet2; regressions in `test-i2cp-session-lifecycle`/`test-i2cp-blinding-info`. |
| AUDIT-DEC24-03 | Implemented / static; Pending CI compilation; Pending CI tests | `MemoryPool`/`MemoryPoolMt` shared-state deleters keep pool state alive; SSU2 `m_RemoteEndpoint` mutex/copy snapshots and explicit send target; `RouterContext` clone/install COW snapshots with `ClearSSU2Introducers`; pool/SSU2/RouterContext race regressions. |
| AUDIT-DEC24-04 | Implemented / static; Pending CI compilation; Pending CI tests | NTCP2 partial 2-byte obfuscated length gets 30 s deadline/generation; shared handshake ownership/snapshots remove establisher lifetime races; fixture covers GCC13 warning; NET-172 admission/options/socket-ownership residuals remain. |
| AUDIT-DEC24-05 | Implemented / static; Pending CI compilation; Pending CI tests | IPC/privsep fixes: `Channel::ChargeProtocolViolation()` unified across framing/semantic refusals; `ChildWaitResult`/pidfd prevents ECHILD false reap; Windows Session 0 accepted and peer lookup fails closed; OpenBSD storage root pathname verified against inherited fd; TorrentStorage explicit OpenParent status; failed RouterSigner Load rollback/retry; Linux daemonization rejected with init-time storage workers; tests/checker pins. |
| AUDIT-DEC24-06 | Implemented / static; Pending CI compilation; Pending CI tests | Lifecycle/concurrency fixes: I2PControl Stop joins before close/drain/restart; SAM/Streaming atomic observable state plus executor-affine AsyncReadSome/AsyncClose; I2PService handler generation admission and executor-serialized teardown; AddressBook subscription worker/stop source/bounded stop and LeaseSet stop completion; GarlicOwnerLease/ECIES OwnerAuthority single-lease use; UDP datagram weak receivers and receiver slot deactivation; Tunnels readiness without 1s sleep and TorrentsTunnel StopCompletion without 8s sleep; TUI IPC CV fixtures. |
| AUDIT-DEC24-07 | Implemented / static; Pending CI compilation; Pending CI tests | Torrent/SAF fixes: BEP 47 padding is synthetic-only (no file/SAF/storage authority, zero verification, selection/RPC alignment); C1/invalid UTF-8 rejection in metainfo/magnet; unified 8 MiB metadata ceiling; bounded pre-copy/post raw datagram admission; exception-safe startup recovery guard; SAF export prune/inspect/consume order, owner-bound control, fail-closed provider document ID, dismissed pending intent cleanup; regression tests. |
| AUDIT-DEC24-08 | Implemented / static; Pending CI compilation; Pending CI tests | Android/Java/JNI: SetupPolicy obtains existing-run decision from `:router` via SETUP control (UI never reads `router_state`); Gradle rejects 32-bit ABIs; compile-free guards and JVM/instrumentation tests; Android CI verifies universal/instrumentation DEX and minSdk 29 and fails on unexpected Lint IDs; API 29 UI/signing/device remain pending manual evidence. |
| AUDIT-DEC24-09 | Implemented / static; Pending CI compilation; Pending CI tests | Packaging/CI/docs prevention: Arch/Artix hicolor dependency, `!debug`, prefix maps, strict namcap/package/payload self-test; Debian DEP-5 Apache-2.0, Testsuite removal, maintainer/NEWS/Boost/policy-rc.d fixes; docs `*.tsv` install; Security workflow ref resolution; hardened `check-workflows.pl` + negative fixtures; static lane expansion; fuzzer dual-list parser; legal header checker; security/CodeQL/docs/CI inventories and historical fork/OS/architecture corrections; AGENTS/skills update. |
| AUDIT-DEC24-10 | Partially closed statically; Pending | December 25 continuation closes CRY-237 capacity cleansing with residual compatibility-holder caveats and the `TorrentsTunnel::InitTorrentFiles` disk-plan/service-commit split (`PROP-2065`). Still open: NET-172 established-session cap, 12-byte options negotiation and full socket/establisher separation; OpenBSD runtime pledge feature-floor policy decision; Android API 29/signing/device lanes, real-provider SAF fault tests, real service/AppArmor/SELinux enforcing and Fedora/Arch/Homebrew current-tree rebuilds; `Stream` callers outside SAM (I2PTunnel/BoostStream closed-stream drains) need executor-affinity review; all current worktree fixes await manual CI. |

## December 24 interoperability harness and parity alignment (static)

| ID | State | Scope and acceptance |
|---|---|---|
| PROP-2001 | Implemented / static; Pending CI compilation; Pending CI tests | `libi2pd/version.h` advertises I2P wire/API version `0.9.71` matching Java 2.14.1 `CoreVersion.PUBLISHED_VERSION` on network ID 2; product 4.1.0 and historical release artifacts remain unchanged; upstream-pin checker pins header/reference agreement. |
| PROP-2046 | Implemented / static; Pending CI compilation; Pending CI tests | `IdentityEx`/`PrivateKeys` verify RSA using Java byte-array DigestInfo mode by default; `RawDigest` explicit only for SU3/hash-operand paths (and raw RouterInfo fixture controls); Java-signed Ed25519/P-256/P-384/P-521/RSA-2048 destinations verified bidirectionally with tampered controls. |
| PROP-2047 | Implemented / static; Pending CI compilation; Pending CI tests | `interop-vector-peer` production-parser harness, `check-vectors.pl --binary` 30 s guard, exact `check-ctest-verdicts.pl` JUnit assertion set, and opt-in `java_mixed_interop` job running isolated Java 2.14.1/native routers on private netid 42 with seeded RouterInfos and exact bidirectional I2CP payloads; workflow gate pinned; manual job not executed. |
| PROP-2048 | Implemented / static; Pending CI compilation; Pending CI tests | SOCKS5 RESOLVE success reply uses fixed `BND.PORT=1` (`SOCKS5_RESOLVE_REPLY_PORT`) rather than the requested port; `test-socks-resolve` updated. |
| PROP-2049 | Superseded by 2026-12-25 static section below: Implemented / static; Pending CI compilation; Pending CI tests | Server-tunnel `rejectUserAgents` boolean + `userAgentRejectList`/legacy list/`none`; POST throttling disabled unless configured with 300/1200/600 s defaults; `docs/user-guide/tunnels.md` updated; keep-alive/pipelined second-request policy now implemented statically by `PROP-2061` (`I2PHTTPServerSession`). |
| PROP-2050 | Superseded by 2026-12-25 static section below: Implemented / static; Pending CI compilation; Pending CI tests | I2PControl knownpeers excludes local router; IPv4/IPv6 status maps native RouterStatus plus hidden/inbound-TCP/floodfill/fast firewalled warning variants to Java `NETWORK_STATUS` ordinals 0..14; hashed password persistence now implemented statically by `PROP-2018` (native PBKDF2 artifact, not Java bcrypt). |
| PROP-2051 / PROP-2040 | Superseded by 2026-12-25 static section below: Implemented / static; Pending CI compilation; Pending CI tests | Address-book subscription parser strips leading-`;` and trailing-`#` comments like Java ConfigParser; HTTPS sources use verified TLS 1.2+ with system/optional bounded anchors, max five I2P-only redirects without downgrade and original-identity metadata (`PROP-2040`). |
| PROP-2052 | Implemented / static; Pending CI compilation; Pending CI tests | I2CP HostLookup completion uses 15 s default (minus 500 ms above 1.5 s), cancels pending timer, reports option-specific failure, suppresses stale late replies; `test-i2cp-session-lifecycle` extended. |
| PROP-2053 | Implemented / static; Pending CI compilation; Pending CI tests | Garlic clove 0x10 four-byte delay instruction skipped consistently in encrypt/decrypt; tunnel-endpoint initial-fragment 0x04 extended options parsed with bounds and truncated-header drop; tests extended. |
| PROP-2054 | Implemented / static; Pending CI compilation; Pending CI tests | Reseed certificates load from `certificates/reseed`, revocations from `certificates/revocations`; legacy CRLs under `reseed` accepted, `.crt` under `revocations` ignored; both complete manifests digested and compared before publish; `test-su3-bounds` updated. |
| PROP-2055 | Implemented / static; Pending CI compilation; Pending CI tests | I2NP/NTCP2/SSU2 compact dates round nearest-second half-up and reconstruct at `seconds*1000+500`; `test-i2np-dispatch-policy` updated. |
| PROP-2056 / PROP-2057 | Superseded by 2026-12-25 static section below: Implemented / static; Pending CI compilation; Pending CI tests | I2PSnark handshake omits `metadata_size` without valid info, rejects invalid/out-of-range remote `metadata_size`, emits `p`/`upload_only`; private primary-only announce; tracker query merge; initial `event=started`; HTTP tracker default port 80 and explicit Host port without rewriting URL; UDP dispatch failure enters failure ladder; peer inactivity 240/480 s both directions; legacy BEP5 PORT type 9 with authenticated non-private identity and shared hint throttle; Android minimal-magnet shape. Prior residual UDP retransmission/backoff is now `PROP-2058`, BEP9 peer ceiling `PROP-2059`, Android `TORRENT-CREATE-V1`/cancel UI `PROP-2060`. |
| CRY-236 / I2P-016 | Corrected by source review | CRY-236 is Implemented / static (`Signer::Sign` bool, `SignVerified`, LS2/encrypted self-verification). I2P-016 is Dropped (not a Java parity gap; Java client send paths reject MetaLeaseSet with STATUS_SEND_FAILURE_META_LEASESET without following entries, and native reports MetaLeaseSet status). Reverse blind-data cache remains `PROP-2005`. |
| DOC-INTEROP-01 | Implemented / static | `tests/interop/vectors/{malformed→valid}/i2np-header-bad-checksum` path fixed in `docs/file-headers.md`; fixture is an accepted typed parse with `checksum_valid:false` reflecting Java fast-reader behavior; docs/parity registers, `docs/torrent/snark-compatibility.md`, `docs/user-guide/*` and CI/testing docs synchronized. |
| OPEN-DEC24-01 | Superseded by 2026-12-25 static section below; remaining runtime evidence Pending | The listed parity items were implemented statically by `PROP-2018`, `PROP-2025`, `PROP-2034`, `PROP-2040`, `PROP-2058`..`PROP-2068` and `CRY-237`. Remaining residuals: `PROP-2002` Sybil, `PROP-2005`..`PROP-2007`, `PROP-2010`/`PROP-2023` SusiMail, `PROP-2015` creation metadata, `PROP-2016` rekey defer, `PROP-2019` service lifecycle, `PROP-2024` conflict view, `PROP-2026` Identicon, non-goal/policy decisions `PROP-2011`/`PROP-2012`/`PROP-2028`, I2PSnark durable/BEP12/endgame/bandwidth, `NET-172`/`SEC-025`, global network/router/verifier privilege separation and core write-denying policy, Android device/UI/SAF, SELinux/AppArmor enforcing and package runtime evidence. No current-worktree compilation, CTest, sanitizer, Gradle, Java peer, mixed-router, package or workflow evidence exists. |

## Manual CI triage and interoperability correction (2026-12-24, static)

| ID | State | Scope and acceptance |
|---|---|---|
| TEST-038 | Implemented / static; Pending CI compilation; Pending CI tests | Stage decoded fixture bytes in `check-vectors.pl`; sign Java identities with generated signing keys; fix mixed-router readiness, start ordering, bandwidth caps, streaming profile and loopback blocklist; preserve diagnostics. |
| TEST-039 | Implemented / static; Pending CI compilation; Pending CI tests | Deliver stopped-service lease completions without moving from the live post completion; cover stream-creation-sync and I2CP no-local-tunnels status paths. |
| TEST-040 | Implemented / static; Pending CI compilation; Pending CI tests | Align POST total-hold, RouterContext config-default and privsep EOF refusal fixtures; update AddressBookSubscription test callers and remove unused book state. |
| TEST-041 | Implemented / static; Pending CI compilation; Pending CI tests | Mixed-router readiness uses Java room service state and published RouterInfo without a TCP probe (Java EventPumper blocks connect/close EOF for 43 min); force loopback reachability, start Java then wait 100 s before native/client so automatic one-hop bootstrap tunnels are not declined, load reference jbigi to avoid Java slow-mode `D` cap, and allow probabilistic unproven-profile retries (TF-1003/TF-1005). |
| TEST-042 | Implemented / static; Pending CI compilation; Pending CI tests | `test-torrents-security` accept-generation fixture establishes the qualified base `I2PService::Start()` admission gate before registering live handlers (TF-1004). |
| TEST-043 | Validated by CI on `b41a608d2` and `129e44979` | Retire a completed `TorrentsTunnel::StopCompletion` only after unlocking its own mutex (TF-1006/RT-022), pin the source shape in `check-control-security.cmake`, and keep `[test] <case>` markers for stackless crash localization in `test-torrents-security` (`eb71a1689`). TSan and OpenBSD stacks independently confirmed the fix need; Linux/OpenBSD/Validation runs on `b41a608d2` passed. |
| TEST-044 | Validated by CI on `b41a608d2`; pre-validation on `2c823cb9f` | Mixed-router native starts with `trust.enabled=true` and `trust.routers=<seeded Java hash>` so `DetectExternalIP` publishes reachable `R` for Java `allowAsIBGW` without a two-router PeerTest (TF-1007); seed-mode diagnostics print RouterInfo capabilities. Both mixed jobs passed on `2c823cb9f` in Linux run `51691288508` and on `b41a608d2` in Linux run `51695163784` (`159805249276`/`159805249287`). |
| TEST-045 | Validated by CI on `b41a608d2` and `129e44979` | Equivalent locked-owner audit: `AddressBook::m_Storage` shared/snapshot/retired-outside-lock and `SSU2Session` on-established callback retirement after unlock; pinned in `check-control-security.cmake`. AddressBook/SSU2/control-security CTest lanes passed in Validation and Packaging runs on `b41a608d2`/`129e44979`. |
| TEST-046 | Validated by CI on `129e44979` | Arch/Artix helper runs `/usr/bin/namcap` with canonical `PATH=/usr/bin:/bin` for namcap FS#66430 and classifies only exact package-scoped Artix hook/TUI/init split dependency warnings as known false positives; `openi2pd-runit` declares `bash` for `/bin/sh` scripts; self-test covers acceptance/unknown/wrong-package rejection. Arch/Artix run `51713849869` passed all ten rows (clean-chroot skipped), with fresh Packaging/Validation/Agent/Security/Metadata runs on `129e44979`. |
| BUILD-044 | Validated by CI on `b41a608d2` | Fix OpenSSL-branch GCC test compile and warning findings: explicit `uint8_t*` Save operands, range-loop temporary, vector construction, missing overrides and unused private field; keep compile-free guards in `check-build-system.cmake`. |
| CI-004 | Validated by CI on `b41a608d2` (production) and `129e44979` (CI/packaging-only follow-up) | Final matrix: `b41a608d2` runs `51695163784` Linux including mixed, `51695167473`/`51695173251` OpenSSL, `51695179296` OpenBSD, `51695185189` Windows, `51695191305` Android, `51695197229` Validation, `51695203165` Packaging, `51695209294` Agent, `51695233704` Security, `51695237840` TSan, `51695243740` AppArmor/reproducibility, `51695256040` Debian, `51695262086` Fedora, `51695268377` Homebrew, `51695274390` metadata all passed; `129e44979` run `51713849869` Arch/Artix all ten rows passed plus `51729572711` Packaging, `51729578907` Validation, `51729584930` Agent, `51729590839` metadata and `51729597314` Security. Opt-in/device/enforcing/package-runtime residuals remain open. |

## December 25 static completion continuation

All rows below are **Implemented / static**, **Pending CI compilation** and
**Pending CI tests** unless stated otherwise. No compiler, CTest,
sanitizer, fuzzer, Gradle/device, Java peer, package, service or workflow
run exists for this uncommitted worktree; historical `4.1.0`/`79cf34a95`/
`b41a608d2`/`129e44979` validation remains historical only. This section
supersedes earlier open-item lists for the listed parity items; resolved
history and previous regression/problem entries stay intact.

| ID | State | Scope and acceptance |
|---|---|---|
| PARITY-DEC25-01 / PROP-2018 | Implemented / static; Pending CI compilation; Pending CI tests | Native `openi2pd-i2pcontrol-v1` PBKDF2-HMAC-SHA256 credential artifact at private leaf `i2pcontrol.passwd` (fresh CSPRNG salt, 16-byte salt/32-byte key, 100k..2M iterations, canonical LF record), legacy plaintext migration only while absent, constant-time verify, token invalidation, `SettingsSaved`, default-password listener rules, locked fail-closed state after ambiguous write, delegated artifact kind 14/private class 21 with ENOENT-only `I2P0` absence marker and spoof rejection. Not byte-compatible with Java bcrypt (`$2a$10$`). Tests prepared: `test-i2pcontrol-credential`, `test-i2pcontrol-parity`, data-storage/artifact tests; `check-control-security.cmake` pins. |
| PARITY-DEC25-02 / PROP-2040 | Implemented / static; Pending CI compilation; Pending CI tests | Verified HTTPS subscription fetching: TLS 1.2 floor, mandatory `verify_peer`, required system trust plus optional bounded `certificates/ssl` anchors (64 files/256 entries/256 KiB per file/1 MiB total, regular non-symlinks, valid window, duplicate DER de-dup, fail closed), SNI/hostname checks, 512-byte URL cap, max five I2P-only redirects without HTTPS-to-HTTP downgrade, original-source metadata/ETag/retry identity and log redaction. No CRL processing; Java 2.14.1 itself does not perform verified `.i2p` HTTPS. Tests prepared: `test-addressbook-subscription-tls`, `test-addressbook-subscription-redirects`, `test-addressbook-subscription-cadence`. |
| PARITY-DEC25-03 / PROP-2034 | Implemented / static; Pending CI compilation; Pending CI tests | Full I2CP MessageStatus table 0..23 (`BadOptions` 12, `Overflow` 13, `LocalLeaseSet` 15, `UnsupportedEncryption` 17, `BadLeaseSet` 19, `ExpiredLeaseSet` 20, `Loopback` 23), `reliability=none` suppression, bounded 256 pending deliveries per destination with CSPRNG token and `(generation,nonce)` fencing, ElGamal DeliveryStatus and ECIES/ratchet ACK token correlation, local/loopback/local-failure and remote LeaseSet classification, single settlement/timeout, publication-token separation. Tests prepared: `test-i2cp-delivery-status`, extended `test-i2cp-blinding-info`/`test-eciesx25519-ratchet-session`. |
| PARITY-DEC25-04 / PROP-2025 | Implemented / static; Pending CI compilation; Pending CI tests | Typed `CONFIG` action metadata, `CONFIG-PREVIEW` validation and 30 s single-use CSPRNG tickets (max 32) bound to queue generation/live revision/observed value, `ADMIN CONFIG-APPLY` delegation only to existing typed bandwidth/share/notransit/loglevel handlers and `noop` when unchanged; no generic config writer or file mutation. Tests prepared: `test-tui-live-config`, `test-tui-protocol`. |
| PARITY-DEC25-05 / CRY-237 | Implemented / static; Pending CI compilation; Pending CI tests | `SecureBytes` full-capacity wipe on destruction/clear/assignment/resize/shrink/reallocation/move including allocation-failure paths, zero unused tail, independent copy storage, copy-then-cleanse move, strong exception guarantee, 16 MiB cap, no implicit vector/string conversion, no cleanse on `swap`. Owns `PrivateKeys` signing/offline keys, `B33OfflineKeys`, `LocalEncryptionKey` scalars, `Destination::m_LeaseSetSecret` and streaming blinding auth secrets. Residual caveats: compatibility `std::vector`/`std::string` holders/params (`I2CPBlindingInfo` auth key/secret, string `ParseLeaseSetSecretOption`, tools/common secret helpers, configuration/auth strings) lack the full-capacity guarantee. Tests prepared: `test-secure-bytes`, extended `test-i2cp-blinding-info`. |
| PARITY-DEC25-06 / PROP-2058, PROP-2059 | Implemented / static; Pending CI compilation; Pending CI tests | HTTP tracker phases 45 s connect/60 s body-inactivity (5 s fast stopped connect) with 8 KiB read buffer; BEP 15 15 s resend doubling to 120 s, max 3 resends, 60 s announce/45 s connect/5 s fast-stop budgets, stable transaction payload/ID, generation-fenced replies and per-tracker failure count; BEP 9 peer metadata ceiling `MAX_NUM_TORRENT_PIECES * 20 * 5 / 4 = 1,638,400` bytes distinct from local 8 MiB metainfo bound. Tests prepared: extended `test-torrents-admission`, `test-torrents-security`, `test-torrents-verify-parity`, `test-torrent-bencode`, `check-control-security.cmake` pins. |
| PARITY-DEC25-07 / PROP-2060 | Implemented / static; Pending CI compilation; Pending CI tests | Android private-root `TORRENT-CREATE-V1` (safe basename source, auto or power-of-two 16 KiB..64 MiB piece size, public/private, flat or contiguous `tier:URL` trackers from 0, max 100 records/2048-byte token/4096-byte line, private requires trackers, catalog refresh) and distinct `TORRENT-CREATE-CANCEL` plus bounded creation snapshot/progress UI and en/es/ru/zh-CN strings. `TorrentControlTest` updated; Android JVM/device CI pending. |
| PARITY-DEC25-08 / PROP-2061 | Implemented / static; Pending CI compilation; Pending CI tests | `I2PHTTPServerSession` keep-alive/pipelined second-request policy: per-request policy/header evaluation, strict request/response framing, bodyless statuses, chunked/trailer bounds, fresh backend with forced close except accepted upgrade, 16 KiB pipeline cap, 100-request cap, 15 s first-header/130 s keep-alive/60 s response-header/300 s I/O-idle deadlines; coalesced bytes parsed as next request, never raw-forwarded. Tests prepared: `test-i2ptunnel-server-http`, extended `test-i2ptunnel-http`. |
| PARITY-DEC25-09 / PROP-2062 | Implemented / static; Pending CI compilation; Pending CI tests | Destination/session `i2cp.enableAccessList`/`enableBlackList`/`accessList`, immutable startup `i2p.streaming.blacklist`, per-destination `i2p.streaming.limitAction` reset/drop/http/http503/custom and per-port overrides; bounded Java peer-token parsing, both-flags deny-all, oversized fail-closed, silent access/blacklist denials before counters, filter/throttle/concurrency/backlog behavior, echo/ping policy; proxy/shared destination options wired. Tests prepared: extended `test-streaming-limitaction`. |
| PARITY-DEC25-10 / PROP-2063 | Implemented / static; Pending CI compilation; Pending CI tests | Ratchet inbound NEXT_KEY guard: current tagset only, one pending next tagset, 128 consumed-tag floor, first-authenticated-tag promotion, weak current/next references, 30 s non-extending previous-tagset expiry, stop/restart cleanup; existing eight-split/180 s NSR bound retained. Tests prepared: extended `test-eciesx25519-ratchet-session`, `test-ratchet-tag-publication`. |
| PARITY-DEC25-11 / PROP-2064 | Implemented / static; Pending CI compilation; Pending CI tests | IPC protocol 7 `RouterStorageReadRequest` 46/`Reply` 47 with fixed file ids 1..4, 32 KiB cap, generation echo, length-only query, Ok/Missing/Rejected, descriptor-free ceilings 9 and 14+32768; daemon reader install/require/revoke and Linux signer delegated-storage requirement; signer retirement bounded 500 ms stop, `Disown` fallback, signature cleanse; `WorkerPid` diagnostics. Tests prepared: extended `test-privsep-protocol`, `test-datastorage-*`, `test-router-storage`, `test-routercontext-update-race`. |
| PARITY-DEC25-12 / PROP-2065 | Implemented / static; Pending CI compilation; Pending CI tests | `TorrentsTunnel::BuildTorrentInitPlan` disk observation without live mutation and `CommitTorrentInitPlan` service-thread generation/live-instance check, single capacity gate, resume/payload/scratch/path/part/document cleanup commit, test checkpoints. Tests prepared: extended `test-torrents-admission`. |
| PARITY-DEC25-13 / PROP-2066, PROP-2067, PROP-2068 | Implemented / static; Pending CI compilation; Pending CI tests | Reviewed Java master reseed anchors (`operator_at_tidepeers.org.crt` serial `4C6BCE5AD82673D643B1BE271FC1BAD1`, renewed `creativecowpat_at_mail.i2p.crt` serial `2324573B7F2FDF93A6`), `https://reseed.tidepeers.org/` default URL and OpenBSD PLIST; upstream `openssl` `af5ec421..711b026c` review (`528eb669` already implemented, no import); tunnel quantity clamp 1..16/reconfigure rejection, NTCP2 Yggdrasil `0200::/7` `/128` admission and SSU2 non-creating profile snapshot. Tests prepared: extended `test-su3-bounds`, `test-tunnelpool-build-backoff`, `test-ntcp2-handshake-bounds`, `test-router-profile-race`. |
| PARITY-DEC25-14 | Implemented / static; Pending CI tests | Synchronize tracking/parity registers and interoperability/feature documentation (`TODO.md`, `ROADMAP.md`, `PROGRESS.md`, `CHANGELOG.md`, `.agents/audits/feature-parity/FEATURE-PARITY.md`, `.agents/audits/interoperability/INTEROPERABILITY.md`, `.agents/audits/feature-parity/**`): append-only proposal rows `static-2026-12-25` (`PROP-2018`, `2025`, `2034`, `2040`, `2049`, `2050`, `2051`, `2056`, `2057` transitions; new `PROP-2058`..`PROP-2068`), test rows `TEST-2030`..`TEST-2043`, feature status/notes, honest static counters, stale residual removal and new static contracts. Documentation synchronization is not dynamic validation. |
| PARITY-DEC25-15 | Pending | Remaining implementation/policy/evidence: `PROP-2002` Sybil; `PROP-2005` reverse blind-data cache, `PROP-2006` LeaseSet receipt/client sub-DB separation, `PROP-2007` client destination negative cache; `PROP-2010`/`PROP-2023` SusiMail; `PROP-2015` creation metadata; `PROP-2016` deferred rekey; `PROP-2019` service lifecycle; `PROP-2024` conflict view; `PROP-2026` Identicon/RandomArt; non-goal/policy decisions `PROP-2011`/`PROP-2012`/`PROP-2028`; I2PSnark durable magnets/BEP 12/endgame/layered bandwidth/live peers; `NET-172`/`SEC-025` transport residuals; global network/router/verifier privilege separation and core write-denying policy; Android device/UI/SAF, SELinux/AppArmor enforcing, service/package runtime; full manual CI matrix and Java differential libraries/tests on the next published commit. |

## December 25b static continuation status

- [ ] **[PARITY-DEC25B-01]** Sybil analysis v1 (`PROP-2002`): Partially implemented / static, Pending CI compilation, Pending CI tests (bounded analyzer/service/TUI/Android read/run UI/opt-in memory-only hash bans); profile first-heard/failed-lookup points, persisted Java report/blocklist compatibility and automatic IP/hostname blocking remain Pending.
- [x] **[PARITY-DEC25B-02]** Client destination negative cache (`PROP-2007`): Implemented / static, Pending CI compilation and Pending CI tests; helper + Destination/I2CP status-17/bad-identity integration prepared; no persistence or send authority.
- [ ] **[PARITY-DEC25B-03]** Runtime service lifecycle (`PROP-2019`): Implemented / static, Pending CI compilation and Pending CI tests (SAM/BOB/I2CP/I2PControl typed toggle, additive rows, TUI and Android closed JNI/UI actions).
- [ ] **[PARITY-DEC25B-04]** Identicon/RandomArt (`PROP-2026`): Partially implemented / static, Pending CI compilation and Pending CI tests (pure renderer library + legal provenance; TUI/Android presentation pending).
- [ ] **[PARITY-DEC25B-05]** Prepared regressions `test-sybil-analysis`, `test-destination-negative-cache`, `test-identicon-render`, `test-runtime-services`, extended `test-blocklist-enforce`/`test-tui-protocol`, and static pins remain Pending CI tests; no local compiler/test runner was run.

## December 25d static interoperability, creation, Sybil, conflict and blind-cache continuation

All rows below are **Implemented / static**, **Partially implemented /
static**, **Pending CI compilation** and **Pending CI tests** unless
stated otherwise. No local compiler, CTest, Gradle, sanitizer, package,
Java peer or workflow was run for this worktree.

| ID | State | Scope and acceptance |
|---|---|---|
| PARITY-DEC25D-01 / PROP-2069 | Implemented / static; Pending CI compilation; Pending CI tests | Reviewed `PurpleI2P/i2pd:openssl` window `711b026c..faa9106`; adopted `e44dd08` as a 10-second linear decaying peer rate with actual received/sent block-length accounting, overflow-safe decay/sample helpers, monotonic timestamp guards and stale-direction reset in `Torrents.*`; `UpdateIdleRates`/fixed sample removed. Test `test-torrents-scheduler` updated; no upstream import or dynamic comparison. |
| PARITY-DEC25D-02 / PROP-2015 | Implemented / static; Pending CI compilation; Pending CI tests | Automatic Unix-second `creation date` on every native creation; typed/canonical imported date and unknown-extra preservation without duplicate keys; bounded optional comment (1024 UTF-8 bytes) and created-by (255) validated before hashing; `TORRENT-CREATE-V2` strict lowercase hex with `-` absence and V1 compatibility at the shared 64 MiB ceiling; TUI `N` uses 4096-byte prompt/request budget with four-catalog strings; Android private-root V2 and SAF closed-envelope metadata plus extended JNI `buildTorrentMetadata`. Tests: extended creator/TUI/Android/JNI fixtures. Residual: optional web-seed/`url-list` creation controls and live Android/device/CI evidence. |
| PARITY-DEC25D-03 / PROP-2002 | Partially implemented / static; Pending CI compilation; Pending CI tests | Added bounded peer-profile first-heard/two-bucket 24h lookup counters with strict persisted scalar parsing, saturation, lazy rotation and conservative NetDb attribution; pure analyzer now applies Java floodfill-only first-heard/lookup-failure formulas. Opt-in blocking adds timed exact literal-address bans (1024 IPv4/256 IPv6, no unexpired eviction, max-expiry merge, own/reserved/hostname rejection/no DNS) alongside 512 hash bans, and wires combined address policy into transport/NTCP2/SSU2/netDb checks with count-only logging. Residual: persisted Java gzip report/`blocklist-sybil.txt` compatibility, live scheduling/device evidence. |
| PARITY-DEC25D-04 / PROP-2006 | Partially implemented / static; Pending CI compilation; Pending CI tests | I2CP local LeaseSet authorization now has generation-fenced pending request receipts, bounded ordered lease snapshots, five-failure exponential rerequest ladder (1..30 s), unchanged-lease suppression beyond a two-minute refresh margin, Java LS1/LS2 timestamp fudge and Start/Stop gate reset. Tests: extended `test-i2cp-session-lifecycle`. Residual: legacy type 21 selection, wire-response non-ID correlation limit, NetDb receipt flags and per-client sub-DB separation. |
| PARITY-DEC25D-05 / PROP-2024 | Partially implemented / static; Pending CI compilation; Pending CI tests | Bounded 200-row `merge-conflicts.txt` sidecar (8/name, 512 KiB, sanitized host-only source labels, atomic artifact, primary/alternative-aware deduping, prune-on-binding changes), locked revision-fenced `GetConflicts`/`ResolveConflict` adopt-or-dismiss sharing the replace rollback, typed `ADDRESS-CONFLICTS`/`ADMIN ADDRESS-CONFLICT-ADOPT|KEEP` IPC and TUI Destinations conflict review/confirmation with four-catalog strings. Tests prepared across address-book/artifact/worker/TUI. Residual: Android conflict-resolution view and live CI/device evidence. |
| PARITY-DEC25D-06 / PROP-2005 | Partially implemented / static; Pending CI compilation; Pending CI tests | Added raw-SPK `BlindedPublicKey` validation and bounded 64-entry memory-only `BlindCache` (forward unblinded-key/destination-hash/current-day reverse store-hash mappings, explicit UTC rollover, deterministic oldest eviction, `SecureBytes` secret/auth storage, no logging/persistence) with `test-blind-cache`. Residual: NetDb/Destination/I2CP wiring, lazy daily rollover integration and Java `router.blindcache.dat` persistence. |
| PARITY-DEC25D-07 | Implemented / static; Pending CI tests | Documentation/contracts: `docs/ci/{SUPERVISOR-APPROVAL,PENDING-VALIDATIONS,VALIDATION-MATRIX,REGRESSION-HISTORY}.md`, `docs/interoperability/` topic index, updated torrent/TUI/Sybil/I2CP/IPC/interoperability docs, seven owning skills and `tests/check-control-security.cmake` source pins. No dynamic validation implied. |
| PARITY-DEC25D-08 | Pending (awaiting supervisor approval) | Approve and execute the fresh manual matrix on the published commits (Linux/OpenSSL 3.x/4.x, OpenBSD, Windows, Android JVM/UI/signing, Validation/sanitizers/fuzz, Packaging/services/distribution, Security/metadata/agent and opt-in Java interoperability); record exact run IDs/SHAs/artifacts and keep historical validation separate. |

### Prepared tests and validation boundary

New or extended tests in this batch: `test-blind-cache`,
`test-torrents-creator`, `test-torrents-scheduler`,
`test-tui-protocol`, `test-tui-terminal`, `test-addressbook-{admin,merge,persistence}`,
`test-artifact-storage`, `test-datastorage-worker`,
`test-i2cp-session-lifecycle`, `test-sybil-analysis`,
`test-blocklist-enforce`, `test-router-profile-{storage,race}`,
`test-netdb-dsrm-correlation`, and Android `TorrentControlTest` /
`TorrentMetadataJniTest`. All are Prepared / Pending CI tests; no local
test execution, compilation, project script or workflow dispatch was
performed for this continuation.

- **[PARITY-DEC25D-06 update]** `PROP-2005` partial now includes shared NetDb/Destination/I2CP BlindCache wiring (`TEST-2059`) beyond the core module; Java `router.blindcache.dat` persistence, explicit empty-FLAG_SECRET marker and wire blind-type preservation remain Pending; b33 default entries and cached-destination HostReply shortcut are wired.

## December 25e static continuation (2026-12-25)

All rows are **Implemented / static**, **Partially implemented / static**,
**Pending CI compilation** and **Pending CI tests** unless stated otherwise.
No compiler, CTest, Gradle, sanitizer, fuzzer, package, Java peer, project
validator or workflow was run for this continuation; historical 4.1.0 and
earlier evidence remains historical. Rows supersede earlier residual lists
for the listed slices.

| ID | State | Scope and acceptance |
|---|---|---|
| PARITY-DEC25E-01 / PROP-2015 | Implemented / static; Pending CI compilation; Pending CI tests | Optional BEP 19 creation web seeds through `TORRENT-CREATE-V3`: shared I2P HTTP authority, max 32 distinct 1..2048-byte URLs, raw `url-list` <=16 KiB, reject duplicates/private, validate before traversal/hashing/admission, emit once and preserve on rewrite, generic non-echo errors. TUI `N` sends V3; Android sends V3/SAF `v1` or `v2` envelope and extended `buildTorrentMetadata` webSeeds signature. Tests: creator/TUI/admission/TorrentControlTest/TorrentMetadataJniTest prepared. |
| PARITY-DEC25E-02 / PROP-2024 | Implemented / static; Pending CI compilation; Pending CI tests | Android address-book conflict screen: `ADDRESS-CONFLICTS 200` all-or-nothing snapshot parser, closed allowlist/prefix 29/28 revision checks, JNI admission for AddressConflicts/AdminAddressConflict, confirmed adopt/keep dialogs bound to captured revision/name/offered label, no automatic replay, 16 strings in four catalogs. Broader SusiDNS source-book views and device evidence remain open. |
| PARITY-DEC25E-03 / PROP-2005 | Partially implemented / static; Pending CI compilation; Pending CI tests | Explicit `secretRequired`/FLAG_SECRET marker preserved/fail-closed for derivation/decryption; wire blind-type preservation/rejection; pure Java 8-field `router.blindcache.dat` codec (64 entries/64 KiB/2048-byte line, canonical base64/identity/timestamp, cleansing, `StateRevision`). Empty marker cannot round-trip in Java file; sub-second timestamps round at native seconds. Residual: atomic artifact storage/lifecycle wiring and live vectors. |
| PARITY-DEC25E-04 / PROP-2006 | Partially implemented / static; Pending CI compilation; Pending CI tests | Immutable LeaseSet receipt wrappers with validation-before-merge, Java merge precedence, RAP-only lookup answer with public/current checks, RAR cap preservation, encrypted-LS2 inner all-false receipt, destination 750 cap, duplicate/older pending completion returns cached LeaseSet. Residual: main NetDb pending LeaseSet request index, owner-implicit receivedBy, legacy type-21/wire non-ID correlation. |
| PARITY-DEC25E-05 / PROP-2002 | Partially implemented / static; Pending CI compilation; Pending CI tests | Per-reason points/sanitization; pure bounded gzip/report/blocklist/retention codecs; protocol v8 types 48/49 and artifacts 15/16/classes 22/23 with nested no-follow directories, `SYB0` marker, canonical report names and bounded listing; daemon `sybil.persistreports`/`retentionhours`/`loadblocklist`/`persistblocklist` with stop-gated callbacks, cadence resume, no-DNS eligibility/caps, fail-closed max-expiry merge and retention removal. Residual: UI exposure of persisted state and live scheduling/storage/device evidence. |
| PARITY-DEC25E-06 / PROP-2026 | Implemented / static; Pending CI compilation; Pending CI tests | Read-only `IDENTITY-ART`/`IDENTITY-ICON` requests (router or live service ticket), strict canonical 8 KiB payloads, native RandomArt/Identicon authority; TUI `i`/`p` no-wrap 11x19 RandomArt modal with fallback/trust wording; Android public address dialog QR/selectable address/Canvas IdenticonView/monospace RandomArt with localized unavailable/trust strings; no SVG/WebView/terminal Identicon. Device/layout/JNI evidence pending. |
| PARITY-DEC25E-07 / PROP-2070, PROP-2071 | Implemented / static (PROP-2070); Discovered (PROP-2071) | Reviewed Java master `c594169..9b12ffe`; adopted `9b12ffe` via `ShouldAnswerCachedRouterInfo` (own RI always, non-self cached RI only floodfill within expiry delay) with tests. `9e0c78a` SSU2 firewall keepalive loop is absent natively and tracked as PROP-2071 (pending design). Stable target remains Java 2.14.1. |
| PARITY-DEC25E-08 | Implemented / static synchronization; validation pending | Protocol v8 (`PROTOCOL_VERSION=8`, types 48/49, private selector 96 bytes with v6/v7 fences) and artifact/private inventory synchronized in `AGENTS.md`, `docs/security/{ipc-protocol,process-capabilities}.md`, configuration/torrent/TUI/interoperability docs, parity registers (`static-2026-12-25e`, `TEST-2060`..`TEST-2070`), and owning skills. All dynamic lanes await supervisor approval on the next published commit. |

## December 26 static parity and hardening continuation (2026-12-26, static)

All rows below are **Implemented / static**, **Partially implemented / static**,
**Pending CI compilation** and **Pending CI tests** unless stated otherwise.
No compiler, CTest, sanitizer, fuzzer, Gradle/device, Java peer, package,
service, project script, validator, workflow dispatch, commit or push was run
for this continuation; historical 4.1.0/earlier runs remain historical only.

| ID | State | Scope and acceptance |
|---|---|---|
| PARITY-DEC26-01 / PROP-2070 | Implemented / static; Pending CI compilation; Pending CI tests | Reviewed upstream `faa9106..a45a0000` and Java master `9b12ffe..92abed93`: `7ef6f67f` allows validated replacement of an inbound NEXT_KEY pending tagset only after 30 monotonic seconds, with timestamp clearing on promotion/reset/termination; `a45a0000`/`92abed93` allow non-floodfill routers to answer fresh cached floodfill RouterInfo replies while own/hidden/unreachable/expiry rules remain. Tests: ratchet and NetDb store/lookup hardening fixtures. |
| PARITY-DEC26-02 / PROP-2072 | Implemented / static; Pending CI compilation; Pending CI tests | `WindowsWorkerSupervisor::StartMonitor()` single-use opt-in jthread observes idle worker death under existing restart ladder, refuses one-shot reseed verifier, uses monitor-then-lifecycle lock order and joins before reset; daemon log/router-storage wiring and explicit Stop. Capability matrix gains Linux-only `Network FdPassSend` and explicit IPC-only `Admin` role mapped from Windows admin; legacy core network+write gap remains explicit. Tests: privsep capabilities/Windows supervisor/isolation. |
| PARITY-DEC26-03 / PROP-2073 | Implemented / static; Pending CI compilation; Pending CI tests | Android router-only JNI entries require exact `Router` role through `AdmitProcessRole` before state access; claim/query, ABI diagnostics, SAF broker and isolated SU3 are closed exemptions. Isolated SU3 claims `Su3Verifier` and installs shared `PR_SET_NO_NEW_PRIVS`+TSYNC seccomp before `InitCrypto(false)`; SAF broker reuses helper and fails closed. Tests: Android role matrix and instrumentation router setup; device/CheckJNI pending. |
| PARITY-DEC26-04 / PROP-2010, PROP-2023 | Partially implemented / static; Pending CI compilation; Pending CI tests | Native mail adds read-only `Pop3Session`/`ListMailbox` bounded CAPA/STAT/LIST/UIDL/TOP-to-RETR fallback, dot unstuffing, canonical UIDL, 256 KiB/1024-message/2048-byte-line limits, MIME header parsing/sanitization and inert attachment descriptors; no DELE/HTML/resources/attachment writes/credential retention. Persistent cache, folders, deletion and background checks remain open. Tests: `test-mail`. |
| PARITY-DEC26-05 / PROP-2006 | Partially implemented / static; Pending CI compilation; Pending CI tests | Main NetDb owns bounded 4096-entry leaf pending LeaseSet lookup table with monotonic non-reused generations, strict deadlines, generation-fenced completion/cancellation and restart clearing; LeaseSet stores distinguish Rejected/Installed/Duplicate preserving bool APIs; DatabaseStore receipts derive RAR/RAP only from pending state and complete on Installed/Duplicate. I2CP tracks bounded GetDate client version, implements Java VersionComparator and selects type-21 below 0.9.7 vs type-37 otherwise with shared fudge/end date. Residual: main lookup dispatch callers, wire response ambiguity, per-client sub-DB separation. Tests: `test-netdb-store-lookup-hardening`, `test-i2cp-session-lifecycle`. |
| PARITY-DEC26-06 / PROP-2005 | Implemented / static; Pending CI compilation; Pending CI tests | BlindCache persistence at `StorageArtifact::BlindCacheFile=17`, fixed `router.blindcache.dat`, 64 KiB chunk framing, private atomic replacement, `BLC0` ENOENT-only marker, class 24, strict direct/delegated validation and cleansing; revisioned snapshot serialization rejects empty required-secret markers; NetDb loads only after Start, suppresses writes on damage, coalesces dirty revision writes outside cache lock, retries failed writes and never writes on Stop/destructor. Residual: live Java vectors and provider/device timing evidence. Tests: `test-blind-cache`, `test-netdb-persistence`, artifact/data-storage/protocol suites. |
| PARITY-DEC26-07 / PROP-2071 | Implemented / static; Pending CI compilation; Pending CI tests | SSU2 firewall keepalive timer/policy: status/family gating, 30 s window/15 s strict cutoff, four slices, 3 s/25 s loop, 256-per-tick cap, published matching-port non-symmetric NAT single-IPv4 collapse; padding-only no-immediate-ACK pings use non-activity send/receive accounting so idle expiry remains authoritative; ACK-only replies retain old activity rule. Residual: live timer/JVM peer evidence. Tests: SSU2 policy/control-plane fixtures. |
| PARITY-DEC26-08 / PROP-2074 | Implemented / static; Pending CI compilation; Pending CI tests | Torrents config-only `torrentdownloadkib`/`torrentuploadkib`/`peerdownloadkib`/`peeruploadkib` with fail-closed 0..1048576 parsing; staged session->torrent->peer check/charge with no partial debit, actual length, cancellation retained debit, peer reset teardown/torrent reset stop, web-source two layers; `limits-v1` unchanged. Residual: runtime layered edits/UI, daemon-wide coordinator, metadata-download charging decision. Tests: `test-torrents-scheduler`, `test-torrents-admission`. |
| PARITY-DEC26-09 / PROP-2075 | Implemented / static; Pending CI compilation; Pending CI tests | `trackerpolicy=flat|ordered` (flat default Java 2.14.1) and `opentrackers=true|false` (false default, public metadata-validated explicit-tracker only, never private/magnet); ordered deterministic tier shuffle/active-tier suppression/monotonic exhaustion/reset hooks; private primary-only. Validated successful public HTTP/UDP tracker responses admit at most 36 deterministic 32-byte I2P hashes to local DHT on service thread with filters, TTL/purge/format unchanged; local DHT refuses inactive/private swarms. Residual live tracker/DHT evidence. Tests: tracker-dispatch/DHT protocol. |
| PARITY-DEC26-10 / PROP-2076 | Implemented / static; Pending CI compilation; Pending CI tests | `PeerRequestPipeline` pure AIMD within native 8..24 ceiling: zero-target bootstrap, 70/90/130% thresholds under tightest layered limit, unlimited slow-start, deterministic floor-zero backoff on throttle/expiry/cancel/endgame/Fast reject, applied-block rate advance, stale/duplicate/unmatched no-refill, choke/handshake/terminate resets; native 60 s expiry, epoch/tuple leases, Fast tombstones, endgame 8/4 and BEP3 CANCEL preserved. Tests: `test-torrents-requests`; Java differences documented. |
| PARITY-DEC26-11 / PROP-2077 | Implemented / static; Pending CI compilation; Pending CI tests | Android SAF AIDL v5 bounded broker creation jobs (max 2, 8 MiB result in exact 1..16384-byte chunks, 30 min deadline, 30 s stall cancel/60 s job fence every 5 s, 120 s terminal TTL) bound to generation/owner/active control/token; provider enumeration/read/hash/encoding only in broker creation executor under ioLock with grant/control/activity gate, old-control cancellation on rebind, resource close on failure, no replay/process retirement; RouterService only grant lease+polling. Closed v3 tiered SAF envelope, flat/tier:URL UI, 16 KiB..64 MiB piece choices, tiered JNI builder Router/StorageBroker only and legacy wrapper. Residual: device/provider stall/death/rebind evidence and ignoring-provider ioLock hold. Tests: Android JVM/instrumentation suites. |
| PARITY-DEC26-12 / PROP-2078 | Implemented / static; Pending CI compilation; Pending CI tests | Local Gentoo/Portage overlay metadata/account/one-service ebuild, Nix/NixOS package+disabled module, GNU Guix package+Shepherd service templates, Windows CHM/runtime-licence/`%APPDATA%` contract and blocked FreeBSD/macOS records; docs/nav/inventory/service checkers and mutation suite updated; no fabricated hashes/manifests/lockfiles/downloads. Residual host `emerge`/`nix-build`/`guix`/installer/runtime validation. |
| PARITY-DEC26-13 / AUDIT-DEC26 | Implemented / static; Pending CI compilation; Pending CI tests | Static audit fixes: mail MIME `detail::` qualification, NetDb duplicate-order/RAR-protection separation, identity visual checker code-form regex and comment wording, `std::uintmax_t{1}` link counts, focused MSVC Sybil tests; Dec 26 source pins in `tests/check-control-security.cmake` and docs/IPC/process/capability updates. No local dynamic validation. |
| PARITY-DEC26-14 | Pending | Manual matrix on published commit (Linux/OpenSSL3/4, OpenBSD, Windows, Android JVM/device signer/UI, Validation/sanitizers/fuzz, Packaging/distribution/host templates, Security/metadata/agent, Java interop). At that historical Dec 26 point push remained pending while remote CodeQL default setup was configured; it was later disabled on 2026-12-31 (`state=not-configured`) and no workflow was dispatched. |

## Permanent autonomous development policy synchronization (2026-12-26, static)

| ID | State | Scope and acceptance |
|---|---|---|
| GOV-012 | Implemented / static; Pending CI tests | Made the permanent autonomous-development policy explicit in `AGENTS.md` (several read-only reconnaissance subagents for every implementation change including small edits, mandatory TODO/ROADMAP/PROGRESS/AGENTS/skills/compatibility-matrix/Git/historical-`gh` preflight, direct justified implementation and deep refactors, static-only local execution including no project scripts/validators/generators/`-fsyntax-only`, active-prompt-scoped Git/workflow/publication authorization without carryover, latest-stable Java equivalence and bidirectional-evidence boundaries, security non-weakening, US English repository artifacts and Spanish final report, tracking/skill updates, and synchronization barrier). Updated the coordination skill/reference, discovery README, all 18 subsystem skills and affected checklists; extended `tests/check-agent-skills.cmake` and `.agent-knowledge-validator.toml` pins; synchronized `docs/testing.md`, `docs/source-documentation.md`, `.agents/audits/ci/SUPERVISOR-APPROVAL.md` and read-only CodeQL observation in `docs/security/github-security.md`. No compiler, configure, CTest, Gradle, sanitizer, fuzzer, project script, validator, workflow dispatch, commit or push ran for this policy increment. |
| CI-DEC26-PREFLIGHT | Pending | Historical read-only `gh` preflight on 2026-12-26 reported remote CodeQL default setup then `state=configured` (`actions`, `c-cpp`, `go`, `java-kotlin`, `ruby`, weekly) with successful historical push run `51827554483` on `3f38dff16`; default setup was disabled on 2026-12-31 (`state=not-configured`). The `6e9a06989` manual batch showed five successes, failed Android run `51821696306` (`Android JVM unit tests`) and Homebrew run `51821724284` (arm64 metadata verification), and twelve cancellations. Those failures are historical and untriaged by this policy-only prompt; fresh manual CI on a published revision remains required and no workflow was dispatched. |

## I2PTunnel and proxy parity continuation (2026-12-26, static)

All rows are **Implemented / static**, **Pending CI compilation** and
**Pending CI tests** unless stated otherwise. No compiler, CTest, sanitizer,
fuzzer, Gradle/device, Java peer, package, validator or workflow was run for
this continuation.

| ID | State | Scope and acceptance |
|---|---|---|
| PARITY-DEC26-15 / CONC-031 | Implemented / static; Pending CI compilation; Pending CI tests | Persistent streaming acceptors have owner tokens and owner-scoped admission/HTTP/rejection policies (`SetAcceptorWithToken`, `SetAcceptorWithPolicy`, `SetAcceptorPolicy`, `RemoveAcceptor(token, clearOwnerPolicy)`). Callback and policy publish atomically; replacement/reset clears owned policy so successors cannot inherit it; `I2PServerTunnel` and SAM STREAM FORWARD/ACCEPT revoke only their exact registration, preserve successors, and SAM clears consumed one-shot tokens before rearm. Start rollback removes only the tunnel's token. Tests extended in `test-i2ptunnel-stop`, `test-streaming-accept-race` and `test-sam-stream-lifecycle`. |
| PARITY-DEC26-16 / PARITY-019 | Implemented / static; Pending CI compilation; Pending CI tests | HTTP/SOCKS per-section authentication is isolated from global `httpproxy.auth.*`/`socksproxy.auth.*`/`http.auth`; explicit sections read literal dotted `auth.enabled/type/username/password/realm/failuredelay` keys (Basic and Digest) while global proxies and paired `httpbidirserver` retain global behavior. SOCKS gained bounded canonical `ipmapping.<ip>=<domain>` mappings without DNS (malformed exact prefixes fail closed), Java type aliases (`httpclient`, `httpserver`, `sockstunnel`, `socksirctunnel`, `ircserver`), and asynchronous upstream-success response/payload handoff replacing synchronous send with deadline/error checks. Tests extended in `test-proxy-auth` (POSIX loopback async success/coalesced/auth-failure/timeout), `test-socks-resolve` and `test-i2ptunnel-targets` (actual config-load propagation); Java config import, DCC, `proxy.i2p` local pages and per-port outproxies remain open. |
| PARITY-DEC26-17 / INT-011 | Implemented / static; Prepared / not executed | Added `tests/interop/I2PTunnelExchange.java`, `tests/interop/tunnel-proxy-exchange.sh` and `tests/interop/proxy-service-probe.pl` for isolated netid-42 loopback bidirectional tests: six positive native/Java HTTP proxy/SOCKS/client-tunnel directions and twelve negative loopback/private/documentation-clearnet controls (six per side, no outproxy configured). Java HTTP proxy uses a transient identity (helper leaves `persistentClientKey` unset); bounded failure logs go to stderr. Added manual `build-linux.yml` `tunnel-proxy-interop` job gated by `java_mixed_interop`, `buildI2PTunnelJars` build, shell-syntax registration, Perl/CMake inventory and static pins. Live execution remains pending supervisor-approved manual CI. |

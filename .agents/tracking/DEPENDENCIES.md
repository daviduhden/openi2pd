<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: cross-front dependencies and work ordering.
-->

# Dependency and work-ordering register

This file complements [MASTER-TODO](MASTER-TODO.md), [TASKS](TASKS.md),
[WORKSTREAMS](WORKSTREAMS.md), [BLOCKERS](BLOCKERS.md) and
[PENDING-VALIDATIONS](PENDING-VALIDATIONS.md). An item listed as blocked
does not stop independent static fronts; it remains in the queue until its
explicit dependency is satisfied or the supervisor authorizes validation.

## External and authorization blockers

VALIDATION-4541 depends on independent supervisor review of each manual
entry on the selected commit. It does not depend on a new release.

| Blocker | Affected work | Required evidence / next action |
|---|---|---|
| CodeQL default setup (restored 2027-01-02) | `REL-4501`, any push/tag/release/publication | Default setup was restored to `state=configured` with explicit user authorization to fix repository CodeQL scanning (`actions`, `c-cpp`, `go`, `java-kotlin`, `ruby`; default query suite); automatic push/schedule CodeQL analysis is expected and recorded/reviewed separately from manual validation. Recheck read-only before each authorized push; validation-supervisor protections and campaign variables remain required for validation and publication. |
| `validation-supervisor` still lacks protection rules; campaign variables are set per authorized dispatch | `VALIDATION-4501`, all future `VALIDATION-*` cases | 4.3.0 and post-release validation completed with exact-SHA evidence; future campaigns still require per-prompt authorization, exact candidate SHA variables, independent review where available and recorded run/artifact evidence. |
| 4.3.0 release and post-publication validation (resolved 2027-01-01) | `REL-4501`, release/package/runtime claims | Commit `089cd1795af0a3ed90bff25fcda3a1b0bda32d08` passed all 18 required workflows; signed `v4.3.0` tag/release and 104 verified assets are published. Post-release commit `4aed8768cbf81c0885303bfe98f0daf7a8383727` passed packaging-metadata, Homebrew, Arch/Artix and Fedora validation, and the tap was synchronized at `961eda9e565704097937ad268c14cd5a29733c4d` (VALIDATION-4537). Residual manual visual/PE/device and optional-lane checks remain as recorded in the release checklist; future metadata updates must not move the tag. |
| OpenI2Pd 4.3.1 release and post-publication validation (resolved 2027-01-02) | `REL-4501`, `BRAND-4501`, `VALIDATION-4538`, `VALIDATION-4539`, `VALIDATION-4540`, `VALIDATION-4542`, release/package/visual claims | Commit `ee73c813d375ebc586ac343dd6498cc00b90d658` passed all 18 required manual workflows plus automatic CodeQL `53280121217` (zero open alerts); signed `v4.3.1` tag/release and 104 verified assets are published. Metadata write `53299564819` was applied in `a60879e25`; `942358557` passed post-publication packaging-metadata `53302581219`, Homebrew `53302644514`, Arch/Artix `53321324171` and Fedora `53303921190`; tap commit `4337827` passed formula run `53302665808` without moving either tag. Residual manual visual/PE/device and optional-lane checks remain pending and unclaimed; preserve `v4.3.0`/`v4.3.1`. |
| Daybreak Blue reports unavailable for `pgp_worker` and `review_grants_retained` | `SEC-4502`, provider/isolation review | Obtain through authorized authenticated channel; do not invent findings or infer verdict from unavailable reports. |
| Windows AppContainer/LPAC backends absent for Network/Crypto/Admin roles | `HARDEN-4502`, `PORT-4504`, Windows optional apps | Implement reviewed backends only with platform validation; keep fail-closed typed refusal and manual Windows lane pending. |
| Windows optional applications and providers have no current MSVC/MSYS2 compile/runtime evidence | `PORT-4504`, `MAIL-*`, `IRC-*`, `PGP-4501`, `OTR-4501` | Manual Windows build, ACL/reparse/Unicode/pipe/DLL closure and provider isolation campaign on exact published descendant. |
| OpenBSD 7.7–8.0, FreeBSD Capsicum, macOS and Android API 29/current devices not available locally | Platform rows and `VALIDATION-*` | Prepare static checks and keep runtime results pending; never convert source review into platform validation. |
| No GPGME/libotr/OpenSSL provider toolchains or real Java/SusiMail/IRC/OTR peers run locally | `PGP-4501`, `OTR-4501`, `JAVA-4501`, `INTEROP-*`, `TEST-*` | Keep synthetic fixtures prepared and use authorized manual CI/mixed harnesses; no local dynamic execution. |

## Internal work dependencies

| Dependency | Unlocks | Shared contract / files | Status |
|---|---|---|---|
| `CONT-4500`, `CONT-4506` continuity and inventory | Every front; coordinator recovery, tracking and skill synchronization | `AGENTS.md`, `.agents/tracking/*`, coordination skill/checker | IN_PROGRESS |
| `BUILD-4501`, `PKG-4501` build/package graphs | Optional mail/IRC/OTR/OpenPGP packages, install components, CI lanes | `build/CMakeLists.txt`, `contrib/*`, `debian/*`, `docs/packaging/*`, packaging checkers | REVIEWING / TESTS_PREPARED |
| `MEM-4501`..`MEM-4504`, `CONC-4501`..`CONC-4510`, `ARCH-4501`, `IPC-4501`/`4502` | Safe process boundaries, lifetime/cancellation contracts, supervisor and worker integration | `libi2pd/*`, `privsep/*`, `daemon/*`, platform sandbox adapters | IN_PROGRESS / REVIEWING |
| `HARDEN-4502`, `PORT-4502`..`PORT-4505`, `SEC-4500`/`4507` | Platform-capable applications, optional Windows clients, secure packaging | `privsep/*`, `applications/*`, docs/security/platform capabilities | REVIEWING / TESTS_PREPARED |
| `PROTO-4501`..`PROTO-4510`, `STORE-4501`, `PRIV-4502`/`4503` | Java-compatible transports/netDb/routing/client protocols; mixed interop | Java 2.14.1 reference, `libi2pd/*`, `libi2pd_client/*`, `tests/interop/*` | REVIEWING / TESTS_PREPARED |
| `JAVA-4501`, `INTEROP-0439`/`0440`, `SNARK-4501` | Parity claims, bidirectional mixed-role evidence for router/client/torrent | `.agents/audits/feature-parity/FEATURE-PARITY.md`, `.agents/audits/interoperability/INTEROPERABILITY.md`, `.agents/audits/parity/data/*.tsv`, interop harnesses | IN_PROGRESS / REVIEWING |
| `MAIL-4501` -> `MAIL-4502`/`MAIL-4503`/`PGP-4501` | Optional mail protocol/MIME/OpenPGP, Android mail and packaging profiles | `mail/*`, Android `Mail*`, `contrib/*`, `docs/user-guide/mail/*`, docs/compatibility/mail | REVIEWING / TESTS_PREPARED (IMAP folder integrated) |
| `IRC-4501` -> `IRC-4502`/`IRC-4503`/`OTR-4501` | IRCv3/OTR desktop, Android IRC and independent OTR validation | `irc/*`, Android `Irc*`, `libi2pd_client/I2PTunnel.cpp`, docs/architecture/irc, docs/architecture/otr | REVIEWING / TESTS_PREPARED |
| `TUI`/`FEAT-0444`..`0447` + `CLI-4501` + `I18N-4501` | Accessible keys, visible optional-client flows, localized CLI/TUI/Android strings | `tui/*`, `mail/main.cpp`, `irc/main.cpp`, `i18n/catalogs/*.cpp`, Android `res/*` | REVIEWING / PARTIAL |
| `AND-4501`/`4502`/`4504`, `FEAT-0442`, `MAIL-4503`, `IRC-4503` | Android lifecycle, Material 3 Expressive, SAF, mail/IRC UI and offline/background limits | `android/app/src/**`, JNI/AIDL/SAF, four locales | REVIEWING / AWAITING_VALIDATION |
| `FEAT-0441`/`0442`, `SNARK-4501`/`4502`, `DEF-*` torrent residuals | Native I2PSnark parity, SAF, DHT/PEX/tracker, comments/ratings, resume/recovery | `libi2pd_client/Torrents*`, Android SAF/broker, tests/interop/torrent | REVIEWING / PARTIAL |
| `UP-4501`, `TOOLS-4501`, `DOC-*` | Upstream dispositions, tools/firewall inventory, human/agent documentation separation | `docs/upstream-sync.md`, `.agents/audits/upstream-sync.md`, `tools/*`, `docs/*`, skills | REVIEWING / TESTS_PREPARED |
| `SNARK-4503`, `SEC-4508`, `PROTO-4511`/`4512`/`4513`, `CONC-4510`, `IPC-4505`, `STORE-4502`, `AND-4505`, `HARDEN-4503`, `MAIL-4504`, `FEAT-0448`, `PKG-4501`, `DOC-4505`, `CRY-4502`, `TEST-4502`, `AUD-4501` | Current dirty-front implementation/review and prepared validation REG-0489–REG-0513 / VALIDATION-4515–VALIDATION-4535 | `TASKS.md`, `.agents/audits/**`, `tests/**`, `Win32/**`, `libi2pd/**`, `libi2pd_client/**`, `daemon/**`, `privsep/**`, `android/**`, `mail/**`, `tui/**`, `contrib/static/**`, docs/skills | REVIEWING / TESTS_PREPARED pending exact-SHA CI |
| `SEC-4502`, `VALIDATION-4501`, `REL-4501` | External evidence, manual campaign and release authorization | `BLOCKERS.md`, `PENDING-VALIDATIONS.md`, release policy/notes | BLOCKED externally (SEC-4502); 4.3.1 released/validated and post-publication metadata/tap validation completed under `VALIDATION-4542` |

## Round scheduling rules

Keep at least one independent implementation writer active on a neglected
front while reviews run; never let one subsystem monopolize capacity. Use
successive rounds after each integrated report. A review of a change is
assigned to an agent distinct from its implementation writer. Shared files
(`build/CMakeLists.txt`, tracking, Android manifest/resources, workflows,
packaging manifests, public headers) have one writer at a time and the
coordinator first fixes the interface. A dynamic validation pending state
never blocks independent static implementation, documentation, test
preparation or packaging work.

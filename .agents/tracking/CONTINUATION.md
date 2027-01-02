<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Resume work

## Current release and metadata handoff (2027-01-02, OpenI2Pd 4.3.1 published)

- Published stable/latest OpenI2Pd 4.3.1 as
  <https://github.com/daviduhden/openi2pd/releases/tag/v4.3.1> from signed
  annotated tag `v4.3.1` (object
  `8233b9c76f0738ccd7cdd90964629b202d9bb2ea`) on validated main commit
  `ee73c813d375ebc586ac343dd6498cc00b90d658`; previous `v4.3.0` remains
  immutable at tag object `f10597a4aa577bb576b607ceaa308306e1ce0616` on
  `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`. The release has 104 verified
  assets; source archive SHA-256
  `3b3bfd910cc7b7540eef7a480dbb7e4304cd92fc6dbbac42f9a214bd086d6fdd`;
  arm64 APK SHA-256
  `7af5a4be2a66dfedfa467161fb88b09fd8cc5ec88346fe8c9054825e7f437709`
  with unchanged production certificate. All 18 required manual workflows
  plus automatic CodeQL `53280121217` passed on the tagged commit; see
  [VALIDATION-4538](PENDING-VALIDATIONS.md#published-431-exact-sha-evidence-2027-01-02)
  for exact run IDs, manifest digests and residual manual limits.
- Current `origin/main` was `3d8f7e374bd3ab1b7aee531d4a3180c969fea5a8`
  (validator terminal-control escaping, REG-0516 / pending
  VALIDATION-4541). The working tree carries the post-publication metadata
  patch from run `53299564819` applied above that commit plus published
  documentation/tracking updates, including the rolling Arch/Artix
  `openi2pd-git` recipe pin refresh to `3d8f7e374`; it has not yet been
  committed/pushed. Neither release tag may move.
- Next concrete actions: review and commit/fast-forward push this
  post-release metadata/docs commit; dispatch `packaging-metadata.yml` check
  mode, `homebrew-formula.yml`, `arch-artix.yml` and `rpm-distribution.yml`
  on its exact commit; synchronize `daviduhden/homebrew-openi2pd` to the
  verified 4.3.1 formula/digest and run its manual formula validation; record
  those run IDs/commit under `VALIDATION-4542` and update release notes,
  checklist and tracking in a second docs commit; then deliver the Spanish
  release report. Keep `VALIDATION-4541` pending separately. Residual
  manual visual/AppStream/rendering, Windows PE-resource/installer and
  optional-client runtime, device-only Android and optional VM/clean-chroot/
  lifecycle/piuparts checks remain unclaimed.

## Validator maintenance handoff (CONT-4506)

Based on `ee73c813d375ebc586ac343dd6498cc00b90d658` and committed in
`3d8f7e374bd3ab1b7aee531d4a3180c969fea5a8`. The coordinator integrated the
changes in `scripts/validate-agent-knowledge.pl` and
`tests/agent_knowledge_validator/test_validator.t` after a separate review
of path handling. The contract, CI skill and tracking records accompany
these changes. The next step is supervised VALIDATION-4541 on the exact
maintenance revision. This maintenance commit follows the tagged 4.3.1
release; it does not change the published release or reuse validation from
its base.

## Historical release handoff — January 2, 2027 (4.3.1 candidate finalization, superseded by publication)

- Baseline published stable/latest remains `v4.3.0` (tag object
  `f10597a4aa577bb576b607ceaa308306e1ce0616` on
  `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`, 104 assets, immutable).
  Current `origin/main` before this handoff's final candidate commit is
  `54e3c4da9e11390462d67637db7bf93804b31e17` (also commits `43d0da815`,
  `fe5053c32`, `f3c35940c` on top of v4.3.0).
- Working tree carries the final candidate corrections over
  `54e3c4da9`: `irc/Otr.cpp` uses a local `FileCloser` deleter instead of
  `std::unique_ptr<std::FILE, decltype (&std::fclose)>` to remove the GCC
  13 `-Wignored-attributes` warning; `mail/Imap.h` and
  `tests/test-mail-imap.cpp` rename `QuoteMailbox` to `QuoteImapFolder`
  to resolve CodeQL alert #7 without suppression or dismissal; policy/
  security/checklist/release-notes/tracking/skills and audit rows
  `REG-0515` / `VALIDATION-4540` are synchronized. No local compile,
  configure, test, validator, script, renderer or workflow ran.
- Observed campaign evidence on superseded candidate `54e3c4da9`:
  - GitHub-managed CodeQL default setup restored `state=configured` for
    `actions`, `c-cpp`, `go`, `java-kotlin`, `ruby`, default query suite
    (`updated_at` 2027-01-02T09:14:52Z). Automatic dynamic run
    `53275401993` completed `success` for all five languages
    (`c-cpp` job `164985590503`); 1 open alert (#7) at
    `applications/LocalSocket.cpp:332`, heuristic false positive from
    `QuoteMailbox` matching `email` across `Quote`+`Mailbox`; fixed by
    the rename.
  - Validation run `53276759298`: supervisor, Desktop metadata/branding,
    source API docs, Perl quality (`Test::More`/`Perl::Critic`),
    ubsan/lsan, fuzz smoke and Agent Skills succeeded; asan/asan-ubsan/
    tsan jobs were still in progress at handoff review time. No first-party
    warning was found in available validation logs; `validation.yml` no
    longer reports the prior `/x` findings.
  - Linux run `53275594792`: 18 of 19 jobs succeeded; `I2PSnark seed and
    download (JN, OpenSSL 3.x)` job `164986190876` failed with
    `Snark deadline during sample.bin recheck` after the 180-second stage
    deadline (the other seven Snark role/OpenSSL jobs passed; recurring
    intermittent harness timeout). GCC 13 floor job `164986190726`
    logged the only first-party compiler warning
    `irc/Otr.cpp:442:67: ignoring attributes on template argument
    'int (*)(FILE*)' [-Wignored-attributes]`. External `javac` notices
    from pinned Java 2.14.1 and Homebrew runner Landlock ABI 8 warnings
    are external/toolchain notices.
  - Other run IDs on `54e3c4da9`: Linux OpenSSL 3.x `53275628884` success,
    Linux OpenSSL 4.x `53275681771` success, Instrumented TSan
    `53276961962` success, Security `53277456525` success, Agent Knowledge
    `53277870573` success, Packaging metadata `53279291574` success;
    OpenBSD `53275953275`, Windows `53276373165`, Android `53276428617`
    (sign job waiting for protected environment approval), Release
    preparation `53277054128`, Packaging `53277913037`, Fedora
    `53277940329`, Debian derivatives `53278020629`, Arch/Artix
    `53278264228`, AppArmor/reproducibility `53278427611` and Homebrew
    `53278551531` were in progress/queued. Obsolete `f3c35940c` campaign
    runs were cancelled; no 4.3.1 tag or release exists.
- Next concrete actions: commit and push the corrected final candidate
  (freeze its full SHA), cancel the obsolete `54e3c4da9` campaign runs,
  dispatch all 18 required workflows with `VALIDATION_SHA`/
  `VALIDATION_WORKFLOW` synchronized per workflow, approve the Android
  production signing deployment once the corrected run reaches it, inspect
  all results/logs and rerun transient failures if any, verify automatic
  CodeQL success with zero open alerts and Linux/validation no first-party
  warnings, then extract/verify the 104 assets and manifests, create/push
  signed annotated `v4.3.1` on the validated commit, publish/verify
  stable/latest, run `packaging-metadata.yml` write mode with the verified
  source digest, apply/validate metadata and tap sync, and update release
  evidence/checklist/CHANGELOG/ChangeLog/tracking without moving tags.
  Download the final-SHA `github-social-preview` 1280×640 PNG from the
  green validation run for manual upload.

## Historical release handoff — January 1, 2027 (OpenI2Pd 4.3.1 preparation)

- Baseline: `main` at `a4f41144079c101b25a16f436e57f09affb698ee` (`origin/main`)
  with `v4.3.0` published stable/latest and immutable (tag object
  `f10597a4aa577bb576b607ceaa308306e1ce0616` on
  `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`, 104 assets).
- Work package: `REL-4501` / `BRAND-4501` / pending `VALIDATION-4538`.
  The working tree contains the static OpenI2Pd 4.3.1 maintenance
  preparation: exact visible `OpenI2Pd` across current human-readable UI/
  metadata/docs/policy while technical identifiers, byte-identical branding
  mirrors/aliases and `logo-original.png` stay unchanged; product/Android/
  package metadata 4.3.1 (Android base `4030100`, arm64 `4030103`, x86_64
  `4030104`, universal `4030105`); `4.3.1 -> 4.3.0` predecessor rule and
  v4.3.0 recovery baseline; CI `github-social-preview` artifact in
  `validation.yml`; prepared 4.3.1 notes/checklist/security/roadmap/docs/
  skills/tracking. Arch/Artix/Homebrew/RPM `source.sha256` pins remain
  4.3.0 until verified post-publication metadata write.
- All eight implementation subagents completed and were integrated; all
  eight read-only reconnaissance reports were received. Static-only checks
  and manual diff review only; no local build/test/validator/script/
  renderer ran. No `v4.3.1` tag or artifact exists yet.
- Next concrete actions: commit/push the integrated candidate, freeze its
  exact SHA, dispatch all required manual workflows (including
  `validation.yml` with `perl_style=true` for the social-preview artifact,
  Android `android_ui=true` + `sign_release=true` with protected approval,
  `release-preparation.yml` `long_soak=true`, `security.yml` base `v4.3.0`,
  packaging/derivatives and Homebrew pre-publication lanes), resolve any
  failures and rerun on the frozen SHA, verify/extract artifacts and
  aggregate checksums, tag/publish/verify stable/latest `v4.3.1`, then run
  `packaging-metadata.yml` write mode with the verified 4.3.1 source digest,
  apply/validate metadata and tap sync, and update release notes/checklist/
  tracking without moving either tag. Download `github-social-preview` from
  the green validation run for manual upload.

## Release handoff — January 1, 2027 (openi2pd 4.3.0 published)

- Final validated main commit before the post-release metadata/docs commit:
  `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`. Signed annotated tag
  `v4.3.0` object `f10597a4aa577bb576b607ceaa308306e1ce0616` points to it
  and must never move.
- Stable/latest GitHub release published:
  <https://github.com/daviduhden/openi2pd/releases/tag/v4.3.0> with 104
  assets. All 102 manifest-listed payload/metadata files passed both
  `SHA256SUMS` and `SHA512SUMS` after download. Source archive SHA-256
  `bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a`
  was independently reproduced. Android APK SHA-256
  `db1346de09cf284ca2a03a42f4c4d176c9fb88463ce800f3fc2c0b053d303093`
  used the existing production certificate
  `7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e` with
  v2/v3 signatures after protected-environment approval.
- All 18 required manual workflows passed on the final commit; run IDs
  and skips are recorded in
  [PENDING-VALIDATIONS](PENDING-VALIDATIONS.md#published-430-exact-sha-evidence-2027-01-01)
  and [release evidence](../../docs/releases/4.3.0.md#release-evidence).
  Optional Fedora VM/Atomic, Arch clean-chroot, Ubuntu upgrade-lifecycle
  and Debian piuparts jobs were skipped; Debian stable upgrade lifecycle ran.
- Post-publication metadata workflow run `53097192859` used the verified
  source digest and updated Arch/Artix recipes, Homebrew formula and RPM
  source manifest. The post-release commit `4aed8768cbf81c0885303bfe98f0daf7a8383727` was pushed to
  `main` without moving the tag; packaging-metadata `53098103552`, Homebrew
  `53098398827`, Arch/Artix `53098420079` and Fedora RPM `53098443070`
  validation passed on it. The Homebrew tap was synchronized at
  `961eda9e565704097937ad268c14cd5a29733c4d` and its formula validation run `53114167482` passed.
- Residual manually validated work remains only where explicitly recorded:
  visual/AppStream/rendering review, Windows PE-resource/installer and
  optional-client runtime, device-only Android migration/shortcuts/themes,
  real Windows service-account/cross-user/AppContainer/LPAC enforcement,
  and optional Fedora VM/Atomic, Arch clean-chroot, Ubuntu lifecycle and
  Debian piuparts lanes. Do not treat automated CI as those checks.
- Next concrete actions: finish recording the post-publication run IDs and
  tap synchronization in the release/tracking commit; preserve `v4.3.0` and
  every historical snapshot below as prior dated context.

## Compaction handoff — December 31, 2026 reconciliation snapshot

- Reference repository state: HEAD
  `ccf8b97d2b2de8959c9174c1c4903334d33223b3` (1850 commits), equal to
  `origin/main`. Reconciled committed series: `de65aa36d`, `d968bb0f3`,
  `aa8c42e0c`, `7cc373267`, `6a2e6d762` (TUI/terminal/Android/branding/
  AppStream), `5009f5ac6` (Snark static scenario parsing), `6de706c2a`
  (SEC-4503 provisioned I2PControl TLS credentials), `d3a176029` (SU3
  DSA-SHA1 reseed interoperability) and `ccf8b97d2` (regression-test
  namespace compile fixes). All earlier 2026-12-30 work previously
  described as uncommitted on `9eea32d8d`, `13b3a4b64` or `80cc108b8`
  is included in the committed history through that series.
- Current worktree is a dirty, unpublished descendant of `ccf8b97d2`:
  the final reconciliation snapshot has 212 paths (211 tracked
  modifications plus one untracked Android test), and concurrent
  docs/skills/tracking writers may still have been finishing when counted,
  so recheck `git status` rather than relying on that lower-bound snapshot.
  It carries the static front recorded as REG-0489 through REG-0513 and
  VALIDATION-4515 through VALIDATION-4535, including Snark helper/harness fixes,
  SEC-4503 test const `X509_NAME` fix, clove/I2NP/NetDb/RouterInfo,
  AddressBook signed ordinary properties, Android internal-first data-dir
  migration plus inverse-audit port normalization/reseed/final lock-fd-
  tombstone-selection review fixes, HTTP proxy parity, Linux supervisor
  namespace/cgroup env wiring, TUI semantic commands/scopes/keymap/secret
  history, I2PControl parity/Host/IDs/Null/Token, mail zero-byte/empty/
  wipe/display, Streaming/Datagram UTF-16 options, I2PTunnel Java config
  parity, Windows desktop orderly session shutdown, static packaging
  Recommends, RouterInfo diagnostic accessor/NetDb final test fixes,
  final docs/skills synchronization with intentional boundary records and
  final integration scan fixes for HTTP interop native 503 expectations,
  I2PTunnel authenticated/unauthenticated compression fixtures and
  RouterInfo legacy NTCP2 IPv4 fallback. No
  commit, push, tag, workflow, compiler, test, validator, script or
  generator was performed for this reconciliation; every new row is static
  and pending authorized CI.
- Only current-revision CI evidence is failed/incomplete evidence, not a
  pass: run `52887020976` on `ccf8b97d2` reported supervisor and
  install-component jobs successful while OpenSSL 3.x/4.x Java interop
  failed only `snark-interop-static` on the old variable-name dereference
  (fixed uncommitted) and the reduced build failed
  `test-i2pcontrol-credential.cpp:128` on the const `X509_NAME` compile
  error (fixed uncommitted). Earlier run `52883791508` failed compile
  errors addressed by `ccf8b97d2` and the Snark parse fix `5009f5ac6`.
  Re-run the full authorized campaign on an exact published descendant.
- New work packages added to TASKS/MASTER-TODO/WORKSTREAMS:
  SNARK-4503, SEC-4508, PROTO-4511, PROTO-4512, PROTO-4513, IPC-4505,
  STORE-4502, AND-4505, HARDEN-4503, MAIL-4504, FEAT-0448, DOC-4505,
  CRY-4502, TEST-4502, CONC-4510 (updated), PKG-4501 (updated) and
  AUD-4501 (`REVIEWING · PARTIAL` boundary record). All implementation
  packages are `REVIEWING · TESTS_PREPARED`; SEC-4503 is
  implemented/static-reviewed with prepared tests pending CI, not
  validated. Matrix arithmetic updated for Concurrency (Active 0/Cases 9),
  Tunnels (6/Cases 4), Client protocols (13/Cases 10), Services (Active
  0/Cases 3) and Instructions and skills (6/Partial 3). Latest published
  release remains v4.2.0; no `v4.3.0` tag exists; HEAD `ccf8b97d2` is
  pushed to `origin/main` with uncommitted changes pending.
- CodeQL default setup is disabled on 2026-12-31
  (`state=not-configured`) with explicit user authorization; historical
  paragraphs below that say it "remains configured" describe the earlier
  state before that change. Pushes no longer trigger automatic scanning;
  workflows remain manual-only and validation-supervisor protection,
  candidate-scoped variables and exact-candidate evidence remain
  unresolved.
- Central inventory: [MASTER-TODO](MASTER-TODO.md) embeds the TASKS rows
  and real WORKSTREAMS matrix (SEC-4507 partial-count bug fixed);
  [DEPENDENCIES](DEPENDENCIES.md), [DECISIONS](../context/DECISIONS.md),
  [PENDING-VALIDATIONS](PENDING-VALIDATIONS.md) and the audit registers
  under `.agents/audits/` remain authoritative.

## Compaction handoff — December 30 cumulative continuity recovery (historical)

- General objective: continue integral openi2pd development in parallel across
  C++23/memory/concurrency/IPC/privsep/security/privacy/portability/OpenBSD/
  crypto, Java parity/interoperability/transports/netDb/routing/client
  protocols, I2PSnark/mail/IRC/OTR/OpenPGP/TUI/keymaps/Android/CLI/i18n/
  branding/upstream/build/tools/packaging/services/tests/CI/docs/skills.
- Historical repository state at that time: local HEAD
  `9eea32d8d6688f92bfad91c956e33fa2f7d2e986` with 301+ modified/untracked
  paths; that snapshot was subsequently committed through `ccf8b97d2` and
  the current dirty descendant is described in the December 31 handoff
  above. No commit, push, tag, release or workflow dispatch was authorized
  or performed for that historical pass. Pinned I2P Java `i2p-2.14.1` at
  `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`; upstream `i2pd:openssl`
  reviewed through `2b9d7aec32d0` (and `27b219d8572f...` recorded in prior
  ledgers), tools/doc provenance noted in PROGRESS/TODO.
- Central inventory: [MASTER-TODO](MASTER-TODO.md) embeds all TASKS rows and
  the real WORKSTREAMS matrix; [DEPENDENCIES](DEPENDENCIES.md) records chains
  and external blockers; decisions are in `.agents/context/DECISIONS.md`.
- Completed in the current recovery: continuity policy in `AGENTS.md`,
  coordination skill and static checker pins; master/dependency registers;
  explicit recovery of all existing workstreams without deleting partial work.
- Completed and integrated static fronts: opt-in OpenPGP packaging
  (Fedora/Nix/Guix), bounded read-only selectable IMAP folder
  (`--imap-folder`), netDb/LeaseSet/I2CP parity fixes (REG-0485),
  read-only inverse audit, documentation separation/navigation/comments,
  and MIME/Android plus mail/IRC/OTR reviewers. All 13 subagents returned;
  no active subagents remain.
- Integrated prior mail/IRC pass: REG-0481–REG-0484 / VALIDATION-4509;
  final integration adds REG-0485 and VALIDATION-4510 through
  VALIDATION-4512; all dynamic validation remains pending supervisor
  approval.
- Documentation/records: public guides under `docs/`; internal audit
  registers consolidated under `.agents/audits/{feature-parity,
  interoperability,build-regressions,security,ci}` with duplicate moved
  summaries removed and links/checkers repaired. `.agents/security/` and
  all affected skills/AGENTS instructions are synchronized.
- Prepared tests/validation: `test-mail*`, `test-irc-*`,
  `test-i2ptunnel-stop`, `test-application-platform`,
  `test-netdb-store-lookup-hardening`, `test-i2cp-session-lifecycle`,
  `test-leaseset2-java213-regression`, `test-leaseset*`, Android JVM/device
  suites, packaging/workflow/i18n/skill/documentation checkers; all rows
  remain `AWAITING_SUPERVISOR_APPROVAL`.
- Blockers: CodeQL default setup was disabled on 2026-12-31 (`state=not-configured`)
  with explicit user authorization, removing the automatic push-scan block;
  `validation-supervisor` still lacks protection rules and exact candidate
  variables; no fresh manual CI, Windows/OpenBSD/FreeBSD/macOS/Android device
  hosts, provider toolchains, real mixed Java/SusiMail/IRC/OTR peers or
  Daybreak Blue reports exist locally.
- Next actions: push the reviewed signed commits only after confirming the
  read-only CodeQL state and fast-forward remote; await supervisor
  authorization for validation and tag/publication. Publication remains
  blocked by validation-supervisor protections and missing exact-candidate
  evidence.

## December 30 final integration state (historical; now committed through `ccf8b97d2`)

All accumulated static fronts and subagent reports were integrated on the
then-uncommitted worktree over local HEAD `9eea32d8d`; that work is now
committed through `ccf8b97d2` and the current dirty snapshot is a descendant.
No active subagents remain; no commit, push, tag, release or workflow
dispatch was performed during that historical pass.
Documentation is separated into public `docs/` guides and internal
`.agents/audits/` registers, with new compatibility/maintainer/security/user
pages, updated MkDocs navigation, consolidated full registers and repaired
links/checkers. Integrated subagent work includes opt-in OpenPGP packaging
(Fedora RPM/Nix/Guix), read-only selectable IMAP mailbox (`--imap-folder`),
netDb/LeaseSet/I2CP parity corrections (REG-0485), the inverse audit,
comment-only source review, and synchronized `.agents/security/`, skills and
AGENTS instructions. Prepared cases VALIDATION-4510 (netDb/LeaseSet/I2CP),
VALIDATION-4511 (IMAP folder/OpenPGP packaging) and VALIDATION-4512
(documentation/navigation/skills/comment review) join the pending register;
all validation remains `AWAITING_SUPERVISOR_APPROVAL`. No local build,
configure, test, validator, script, generator, emulator or workflow ran.
CodeQL default setup was disabled on 2026-12-31 (`state=not-configured`)
with explicit user authorization, so automatic push scanning is inactive;
the unprotected/incompletely configured `validation-supervisor` environment
still blocks validation campaigns, and no exact published candidate or fresh
CI evidence exists.

## Latest state (December 30 cumulative continuity recovery and parallel fronts)

The committed series through `ccf8b97d2` includes SEC-4507 corrections
(REG-0465–REG-0480, VALIDATION-4508) and the optional mail/IRC
modernization pass (REG-0481–REG-0484, VALIDATION-4509), together with the
other 2026-12-30/31 work; the dirty snapshot on top adds REG-0489–REG-0513
and VALIDATION-4515–VALIDATION-4535. The centralized inventory is
[MASTER-TODO](MASTER-TODO.md) with [DEPENDENCIES](DEPENDENCIES.md); permanent
continuity rules are in `AGENTS.md` and the coordination skill. Recovery of
forgotten tasks, packaging OpenPGP, read-only IMAP folder selection and
netDb/LeaseSet parity are active static fronts; wait for every subagent and
integrate before finalizing. See [PROGRESS](PROGRESS.md),
[TASKS](TASKS.md), [BUILD-REGRESSIONS](../../.agents/audits/build-regressions/BUILD-REGRESSIONS.md) and
[PENDING-VALIDATIONS](PENDING-VALIDATIONS.md). Six parallel static audits plus
independent reviews covered router/client/torrent/Android/TUI/harness/
platform/workflow/upstream gaps; demonstrated defects were fixed and the
unsupported OpenBSD `unix` broadening was rejected in favor of minimal
`stdio` (only Network retains `unix`). The mail/IRC pass adds SMTP AUTH
PLAIN/251/252, safe HTML links, RFC 2231 continuations, non-exportable
PGP/MIME leaves, move-only cleansing, IRC alt-nick/IRCv3/queued transitions,
libotr poll frame drain and Android HTML/Reply All/Invite handling. All
validation remains pending the supervisor on an exact published descendant;
no build, test, validator, script, workflow, device, emulator or Git write
ran locally. Do not treat static source review or historical CI as current
validation. At that historical point push was blocked by managed CodeQL
default setup and unprotected `validation-supervisor`; CodeQL default setup
was later disabled on 2026-12-31 (`state=not-configured`), while the
unprotected `validation-supervisor` still blocks campaigns and no
release/tag exists.

The December 30 Windows optional-application/portability pass,
release-preparation documentation pass and compile/warning follow-up are
committed locally on top of `d309dd6ef8da1d821c13eb0cacbd357e8b04bb48`
(not pushed) and statically reviewed only (PORT-4504, VALIDATION-4504,
REL-4501). The warning follow-up closed definite compile/link blockers found
statically in Windows optional OpenPGP, test-application-platform,
test-tui-ipc-regression, CredentialStore aliases, POSIX private-directory
fsync and Android SetupFragment lifecycle; fresh CI and optional Windows
client compilation remain pending. Read
`docs/platforms/compatibility.md`, `docs/architecture/platform-capabilities.md`,
`.agents/skills/openi2pd-portability/SKILL.md` and
`.agents/skills/openi2pd-release/SKILL.md`. Windows mail/IRC/OTR adapters
and the bounded eight-client TUI pipe are in the working tree; Windows
OpenPGP currently runs inside standalone mail and still needs a reviewed
helper process for POSIX parity. ReactOS is an explicit experimental
Win32 gate; FreeDOS/remote-only gates fail closed. Release notes
(`RELEASE.md` and `docs/releases/4.3.0.md`), `CHANGELOG.md`, the
release checklist, Android/security/packaging documents and release skills
were aligned with the candidate and its known limits; recipe checksums
that depend on a published 4.3.0 archive remain pinned to verified 4.2.0.
No builds, tests, validators, workflow dispatches, Git writes or releases
were performed for these historical passes. At that historical point
push/tag/publication was blocked because GitHub-managed CodeQL default
setup was configured and automatic on push; default setup was disabled on
2026-12-31 (`state=not-configured`), while `validation-supervisor` still
lacks protection rules and the repository variables still point to
`build-linux.yml` at `d309dd6ef`.
The pending Windows/provider/experimental and release validation cases are
recorded in [PENDING-VALIDATIONS](PENDING-VALIDATIONS.md) and
[BLOCKERS](BLOCKERS.md); preserve every earlier work package and its
validation barrier.

Start at [AGENTS.md](../../AGENTS.md). The December 30 static review
passes add corrections REG-0439 through REG-0452 in
[BUILD-REGRESSIONS](../../.agents/audits/build-regressions/BUILD-REGRESSIONS.md) and pending cases
VALIDATION-0439 through VALIDATION-0452 in
[PENDING-VALIDATIONS](../../.agents/audits/ci/PENDING-VALIDATIONS.md). The
historical `13b3a4b64fe5c8fd0371e110176ba6a8a97d4604` baseline and
`80cc108b8`/`9eea32d8d` snapshots are now included in the committed series
through `ccf8b97d2` (`de65aa36d`, `d968bb0f3`, `aa8c42e0c`,
`7cc373267`, `6a2e6d762`, `5009f5ac6`, `6de706c2a`, `d3a176029`,
`ccf8b97d2`); the current dirty worktree is an unpublished descendant with
REG-0489–REG-0513 and VALIDATION-4515–VALIDATION-4535. No `v4.3.0` tag or
release exists; the signed release tag `v4.2.0` fixes the comparison
baseline at `083c2f2357a6ffb9a871787410053f7f80e20a60`. Current
origin/main equals HEAD `ccf8b97d2b2de8959c9174c1c4903334d33223b3`
(1850 commits). The dirty worktree still has no dynamic result; CodeQL
default setup is disabled (`state=not-configured`) as of 2026-12-31, and
publication remains local pending validation-supervisor protection,
candidate-scoped variables and an authorized campaign. Recheck HEAD and
the diff. Post-release recipe changes belong on main. Earlier Git, lint
and CodeQL permissions have expired.

Preserve all unpublished commits and working files. Start with the
[work register](TASKS.md), including dependencies and the current
coordination checkpoint. REG-0435 through REG-0438 cover the embedded
host, directory lock, transport proxy and netDb decisions. Subsequent
work adds SAM streams and mixed exchanges, torrent revision checks and
SAF ownership, the terminal and Android workspaces, supervisor and log
profiles, optional clients and a separate workflow approval job.
Review each consumer before replacing any partially integrated file.
Recover the current assignments from [TASKS](TASKS.md). MEM-4503 covers
publication settings, invalid input and access controls before creation or
reuse. Review CONC-4506 against the acknowledgment paths. Follow IRC-4503
through Android route tickets, isolated session, view protection, APK
exports and named application reports. The UI, service, transfer and
synthetic fixtures are connected. Independent review tightened whole-line
acknowledgments, pending input, target and text checks. PROTO-4508 shares
blinded refresh policy across Destination, Streaming and Datagram. Inspect
the signed UTC day and the last FIN authority before changing the cache.
SNARK-4501 pairs the manual Linux job with the swarm fixture.
UP-4501 traces partial pieces and storage errors to the December snapshot.
Follow STORE-4501 through directory traversal, RI retries, profile reload and
PRIV-4502 through subscription publication, inactive origin grants and
restart. CONC-4507 covers outstanding waits and detached downloads.
Keep PROTO-4509 request dates consistent across the external callers.
CONC-4508 separates individual cancellation from group withdrawal.
Inspect shared waiters, stopped lookups and UTC ambiguity. PRIV-4503
checks the scope and lifetime of authenticated I2CP type 42 updates.
Trace the record authority through renewal, cache hits, retained
streams and datagram sessions. Reimport needs fresh verification even
when the signed publication is unchanged. STORE-4501
class 15 reserves `PP00` for a confirmed absent profile. Inspect both
the worker and the profile reader before altering the receipt. Update
[workstream membership](WORKSTREAMS.md) with technical states (CONT-4506).
PROTO-4510 covers missing data after SYN, 32-bit sequence handling,
monotonic ACK credit and cancellation. Review both timer and direct ACKs.
For PGP-4501 follow `mail/Smtp.h` through `PgpMime.h`, `OpenPgpWorker.*`
and `GpgmeProvider.cpp`. Keep the provider opt-in. The helper must start
before input or account secrets. Trace the terminal and Linux floor job
through to the unprivileged provider fixtures. Check the separate Debian
profile against both supported GPGME branches and the package matrix.
SVC-4501 and PKG-4501 include opt-in client builds and log migration.
PORT-4502/4503 are experimental source ports. Keep the opt-in CMake
gate, peer credential tests, role admission and distribution status in
sync. Verify FreeBSD descriptor rights and persistent message credentials
separately from local TUI pathname credentials on all three systems.
CI-4502 covers disposable identities and a required named test set.
Follow CONC-4509 across failed initial configure and restart. MEM-4504
checks admission before data cleanup and keeps tunnel scan bytes bounded.
Startup and reload now stage one input per selected file through
`TunnelConfigInput.h`. Check the 256-file and 4 MiB budgets, including
filter growth, against the new `test-tunnel-config-input`. Revisit
`test-tunnel-storage-scan` and key/cache semantics after reader changes.
CI-4502 and the new SVC-4501 templates have independent source reviews
and need real guest and service checks. Follow HARDEN-4501 through the
linked Linux ELF images and TEST-4501 through the exact seven or eight
group-cleared cases. Check CRY-4501 from provider initialization to the
per-call context, early returns and fixed array guards in both transports.
Trace retry ownership in `RouterContext.cpp` through the fixed record tests.
Review `mail/StoreDrafts.h` against explicit Unix saves and locked restores
in MAIL-4502. This file format has no automatic migration or send authority.
Check MEM-4504 torrent activation rollback and duplicate RPC paths before
changing shared destination retention.
Trace CONC-4510 from an admitted stop request to the Windows host loop.
CORE-4501 shares `libi2pd/Decimal.h` among local profiles, routes, IPC
and the Windows idle-child fixture. Preserve canonical versus editable
number spellings and the production worker argument shape.
The desktop and installer review found this gap after the language and
branding changes. The new IRC-4501 regression concerns split replies,
005 changes and restaging a roster. All three groups need
actual kernel and service evidence. Follow MEM-4501 through the pooled
RouterInfo constructor, artifact loader, JNI snapshot, signed fixtures
and TOOLS-4501. Check for an available independent verdict before relying
on a named reviewer. The assignments are in TASKS.
Optional clients use `applications/RouteGuard.*`. Review a new route
before and after loopback connect. The listener generation is valid
only on the checked connection. Keep `irc/Otr.cpp` out of the router.
See IPC-4501 through IPC-4503 for service and listener lifetimes.
IPC-4504 separates frame delivery from applied writes. Keep the
administrative code and tunnel receipts in sync across the terminal,
JNI and Android readers. Return to FEAT-0446 for complete target review.
For CLI-4501 follow `ConsoleOptions` through the local TUI channel
and `ConsoleReport.h`. SEC-4501 covers private destination key inputs
and the distinction between refusal and first use. Check private class 25,
create-only publication and the span adapter in MEM-4502 together. Follow
CONC-4502 through idle resume, key replacement and the registry. For
CONC-4503 inspect `LeaseSetRefresh.h`, `GarlicRoutingPath` and all
three consumers. Each can drop a path independently. A stopped
destination can refuse a lookup synchronously. CONC-4504 consolidates
delayed ratchet replies, blinded refresh and datagram retirement.
CONC-4505 ties both reply-key submitters to the running publication
or router service. Keep refusal synchronous. Never count local
admission failure as evidence against a remote router.
Follow PROTO-4505 through both halves of `UDPTunnel.cpp` and the
destination registration gate. Check the per-message protocol and
local admission result separately from remote acknowledgments.
Review PROTO-4506 in `I2CP.cpp`, PROTO-4507 in `SOCKS.cpp` and `SAM.cpp`
and SNARK-4502 in `TorrentsDHT.cpp` and `TorrentsTunnel.cpp` together
with `DatagramDelivery`. An absent cancellation owner means revocation
when a caller supplied a grant. A default send has no such condition.
For PROTO-4502 compare `I2NPProtocol` ingress with `NetDb` role, peer
and reply policy. Keep DSRMs distinct from tunnel replies. See
PROTO-4504 for Streaming verifier order and INTEROP-0439 for mixed peers.
Resume the optional Unix clients at MAIL-4501/4502 and IRC-4501/4502.
Read `mail/AppWorker.h` and `irc/Runtime.cpp` alongside their terminal
consumers. The two interfaces share local route checks, but they have
separate policies for drafts, attachments, queries and profile storage.
Preserve the distinction between `client` and `ircclient` when editing
the examples and the checker. The unfiltered example on port 6668
does not satisfy an IRC ticket.
The Unix IMAP reader uses its own `client` route at 7661, without
external mode. `I2PD_APPLICATIONS_REQUIRED` in `build/CMakeLists.txt`
guards explicit package selections. Include the matching manual.
MAIL-4503 connects the Android workspace to opt-in listeners.
Retain an explicit setup step and protect user-managed files.

Fold-aware navigation uses AndroidX Window 1.5.1. Resume at
`UiWindowLayout`, `UiPanes` and the posture test. A payload selection
now carries five strings and must call `prepareSafMappingChange` while
holding the original mapping ticket. Follow recheck and pause through
the native disk job. The daemon checks direct log admission before
loading an identity. Inspect the new alias refusal in
`tests/daemon-recovery.pl` and the redaction boundary on both worker
platforms. The Windows workflow accepts a source SHA, not a tag name.
See the [approval contract](../../.agents/audits/ci/SUPERVISOR-APPROVAL.md) before
assessing manual evidence.

Keep this series local pending supervisor-authorized validation. CodeQL
default setup is disabled (`state=not-configured`) as of 2026-12-31;
historical text in older sections that says it "remains configured" refers
to the earlier state. Resume from the
[parity handoff](../../.agents/audits/feature-parity/CONTINUATION.md) and
review [pending cases](../../.agents/audits/ci/PENDING-VALIDATIONS.md) on
the selected SHA.

- **FMT-01 and REG-421**. Review the [validation register](PENDING-VALIDATIONS.md)
  before claiming coverage of the reformatted sources. Trace CFG-TRUST
  and CLI-STATUS separately in [TODO](TODO.md).

- **DOC-SPLIT** moves internal histories out of the installation tree.
  Review [public navigation](../../docs/index.md), docs/mkdocs.yml,
  CMake Documentation filters, packaging contracts and the split policy
  checks together. Finish the [pending validations](PENDING-VALIDATIONS.md).
- **REL-420**. See [release evidence](../../docs/releases/4.2.0.md#release-evidence)
  for the exact runs and remaining platform and interoperability limits.
- **Network and clients**. Inspect the latest [progress](PROGRESS.md)
  before changing per-section proxy authentication, SOCKS UDP mapping,
  accepted-stream ownership across reload, or pending LeaseSet lookups.
  Compare both roles using isolated synthetic peers. No mixed-network
  result follows from source review.
- **References**. Java `i2p-2.14.1` at
  `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` is the stable comparison.
  The router openssl review reaches `27b219d8572f67720a93ba56717786ff85773ae9`.
  [Reference sources](../context/REFERENCES.md) distinguish imports,
  experimental Java work and fixture versions.

The security pass originally prepared on `9eea32d8d` (now committed through
`ccf8b97d2`) covers
SEC-4504/AND-4504 status and Android manifest/XML/export hardening,
HARDEN-4502/PORT-4505 platform worker isolation and portability, SEC-4505
core audit fixes (SAM read guard, BOB reply queue, canonical numeric proxy
targets, Sybil/mail private storage, `LogPathLabel`, TUI verifier) and
SEC-4506 packaging/example/service hardening. Independent reviews found and
integration fixed REG-0462–REG-0464; prepared manual case VALIDATION-4507
lists all platform/ASan/TSan/packaging checks. Preserve OpenBSD production
`SOCK_SEQPACKET`, Linux cgroup non-rollback documentation, Windows explicit
`AcceptBoundTestPeer` test seam/protected directory DACL and macOS
`BLOCKED_BY_PLATFORM` credential status. No build, test, validator,
workflow or Git write was performed; all remain static pending an exact
published descendant.

The earlier pass on local HEAD `9eea32d8d` (now committed through
`ccf8b97d2`) adds OTRv3 SMP and IRCv3
tags, mail contacts/search/staging recovery, real-state RPC fields with
strict `torrent-set` rejection and a registered `test-torrents-rpc`, bounded
asynchronous SAM/BOB hostname resolution, Android Settings autostart
recovery and localized Fastlane metadata, NixOS exit-75 restart/hardening,
verified upstream/documentation pins and a fresh Java-receiver Snark repair
harness. Its prepared case is VALIDATION-4506; all behavior remains static
pending manual CI on a published descendant. Review the new RPC test
registration, i18n key parity, Android locale fixture inventory and Java
harness API assumptions first. NickServ/ChanServ credential commands,
broader RPC writes, persistent mail contacts, Windows staging leaf deletion
and manual host/device/mixed-client evidence remain open.

The UI modernization on `80cc108b8` (now committed in `de65aa36d` through
`6a2e6d762`) covers the active
TUI/Android redesign prompt only (FEAT-0444–0447, AND-4502, DOC-4503). TUI:
offline/truncated states, explicit semantic Focus/Selection roles, grapheme
cluster text helpers with U+200D kept sanitized, environment-hinted paste and
Windows truecolor, privacy snapshot clearing, Welcome marker requiring
explicit `:write`, registered raw-key actions, NetDb/publication/admin/queue
diagnostics, destination base64 detail and sanitized notices. Android:
`SettingsRestart`, protected/replaced local-network dialog recovery,
`UiFactory` Material components and danger roles, structured Address Book
export filter, bounded torrent inputs, Logs/Address Book/Runtime admin
capture claims, localized technical labels and JUnit-report fixture
requirements. Independent TUI/Android reviews found and integration fixed
the defects recorded as REG-0486/REG-0487 with prepared case
VALIDATION-4513. No compile, Gradle, test, checker, workflow, emulator or
Git write ran; all behavior remains static pending an authorized exact-SHA
campaign. The queued Vi/Emacs navigation and Android Material 3 Expressive
prompts remain unexecuted FIFO.

The branding/visual-identity prompt is implemented statically in the same
committed series through `ccf8b97d2` (BRAND-4501, DOC-4503; dirty follow-up
snapshot disclosed above). It adds canonical SVG variant,
application-icon, semantic-icon, token, terminal-mark and GitHub artwork
families; byte-identical docs/guideline mirrors; brand/design/iconography/
social manuals; TUI Welcome/Privacy/About text marks and `:about`; Mail/IRC
text identity; Android adaptive/monochrome/theme/Expressive motion polish; and
AppStream metadata with packaging/CI consumers. Five new branding/design skills
and AGENTS/constraints were synchronized. Independent reviews fixed REG-0488
with prepared case VALIDATION-4514. Preserve supplied `logo-original.png`
(SHA-256 `9e8dc2d7...`, C2PA/generative-origin metadata) and all frozen
technical identifiers. No compiler, generator, test, validator, renderer,
workflow or Git write ran; all visual/store/package/device checks remain
manual pending an authorized exact-SHA campaign.

Check [TODO](TODO.md) and [priority](PRIORITIES.md) for individual IDs.
Keep this handoff short. Move completed history to the progress log.

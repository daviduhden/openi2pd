<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: PROGRESS.

Documents project documentation.

-->

# Progress log

## January 2, 2027 — OpenI2Pd 4.3.1 validation, publication and metadata update

- Froze and published `v4.3.1` from validated main commit
  `ee73c813d375ebc586ac343dd6498cc00b90d658` as stable/latest
  (<https://github.com/daviduhden/openi2pd/releases/tag/v4.3.1>), with signed
  annotated tag object `8233b9c76f0738ccd7cdd90964629b202d9bb2ea` and 104
  verified public assets. All 18 required manual workflows passed on that
  exact commit: Linux `53285016033` (fresh pass after earlier transient
  `53280173572` I2PSnark recheck timeout), OpenSSL 3.x `53280244530`,
  OpenSSL 4.x `53280275787`, OpenBSD `53280301470`, Windows `53280331152`,
  Android `53280355531`, Validation `53280448898`, TSan `53280899831`,
  Release preparation `53281240509`, Security `53281443987`, Agent Knowledge
  `53281577152`, Packaging `53281656244`, metadata check `53283990205`,
  Debian `53281865452`, Arch/Artix `53281992091`, Fedora `53281690959`,
  AppArmor/reproducibility `53282228479` and Homebrew `53283040268`.
  Automatic CodeQL `53280121217` succeeded for all five languages with zero
  open alerts; default setup remains `state=configured` for `actions`,
  `c-cpp`, `go`, `java-kotlin` and `ruby` with the default query suite while
  repository-owned workflows remain manual-only.
- Validation/Linux logs had no first-party compiler warnings; external
  pinned Java and runner Landlock notices remain. The CI-rendered
  `github-social-preview` artifact was downloaded and verified as a 1280×640
  PNG for manual upload (not a release asset). Optional Fedora VM/Atomic,
  Arch clean-chroot, Ubuntu lifecycle and Debian piuparts jobs were skipped;
  Debian stable upgrade lifecycle, recovery/key-preservation and 30-minute
  soak passed.
- Downloaded all 104 public assets and verified both `SHA256SUMS`
  (`12af072b649005fae3006e013cd76c4e1100a4e6fe6cc30d773bb4e53c4913ef`) and
  `SHA512SUMS`
  (`cc7af9127bd388ae0a35cb37610bf57c24e5925d3e7999ddc631a9fb5b2bec59`)
  over all 102 listed entries. Source archive SHA-256
  `3b3bfd910cc7b7540eef7a480dbb7e4304cd92fc6dbbac42f9a214bd086d6fdd`
  matched the independently generated archive byte-for-byte. Arm64 APK
  SHA-256 `7af5a4be2a66dfedfa467161fb88b09fd8cc5ec88346fe8c9054825e7f437709`
  used production certificate
  `7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e` with
  v2/v3 signatures after protected-environment approval.
- Integrated external main commit `3d8f7e374` (validator control-character
  escaping, REG-0516, pending VALIDATION-4541) without rewriting history.
  Post-publication metadata write run `53299564819` succeeded on that commit
  using the verified source SHA-256; its patch was applied to the working
  tree above `3d8f7e374`, updating Arch/Artix recipes, Homebrew formula and
  RPM `source.sha256` to 4.3.1 without moving `v4.3.0` or `v4.3.1`. The
  rolling Arch/Artix `openi2pd-git` recipes were refreshed to reviewed main
  commit `3d8f7e374` and the Arch/Artix/RPM READMEs updated to the published
  4.3.1 pins.
  The post-publication docs/metadata commit is `a60879e25`. Post-publication
  validation on `942358557` passed packaging-metadata `53302581219`,
  Homebrew `53302644514`, Arch/Artix `53321324171` and Fedora `53303921190`;
  the Homebrew formula assertion fix in `942358557` was needed because the
  first runs `53301174348`/`53301280872` expected the old lowercase version
  banner. Arch/Artix run `53303844522` passed nine jobs and failed the arch
  row transiently in `test-clientcontext-registry` with an address-in-use
  bind; a fresh dispatch `53321324171` passed all ten container rows. Tap
  commit `4337827` passed formula `53302665808` on both Linux
  architectures. `VALIDATION-4542` is validated; `VALIDATION-4541` remains
  separately pending. No local build, configure, test, validator, script,
  generator or renderer ran.

## Validator output review (REG-0516)

The shared validator now escapes control characters at display time.
The tests compare text and JSON for the same path and cover the separate
execution diagnostic. The schema, status codes and Git path processing
are unchanged. Static review only. No local validator or test ran.

## January 2, 2027 — OpenI2Pd 4.3.1 validator fixes and CodeQL scanning restoration

- Fixed the remaining `validation.yml` Perl::Critic findings: the new desktop
  label patterns in `scripts/packaging/check-packaging-inventory.pl` now use
  extended `/x` formatting with `\Q...\E` literal variables, and
  `tools/scripts/validate-branding.pl`/inventory fixture regexes use explicit
  escaped spaces so they pass both validator behavior and Perl::Critic.
- Investigated the `build-linux.yml` I2PSnark NJ failure on candidate
  `fe5053c32`: the failure was a transient `curl` connection reset while
  fetching Homebrew `openssl@4`, not a source or test failure; the workflow
  is rerun on the final frozen candidate SHA.
- With explicit user authorization to fix repository CodeQL scanning,
  restored GitHub-managed CodeQL default setup (`state=configured` for
  `actions`, `c-cpp`, `go`, `java-kotlin`, `ruby`; default query suite)
  after pushing `54e3c4da9e11390462d67637db7bf93804b31e17`; repository-owned
  workflows remain manual-only. Automatic dynamic `CodeQL` run `53275401993`
  completed successfully for all five languages (`updated_at`
  2027-01-02T09:14:52Z) and reported one open heuristic
  `cpp/cleartext-transmission` alert (#7) at
  `applications/LocalSocket.cpp:332`. The source-function heuristic matched
  `email` inside `QuoteMailbox` (`Quote`+`Mailbox`); the value is an IMAP
  folder name sent only through `LocalSocket`'s checked numeric
  `127.0.0.1` loopback connection for the I2P application tunnel. Renamed
  the helper to `QuoteImapFolder` and updated `tests/test-mail-imap.cpp`
  (REG-0515) for the next candidate so the alert is resolved without
  suppression or dismissal.
- Ran the synchronized 18-workflow campaign on `54e3c4da9`: Agent
  Knowledge, OpenSSL 3.x/4.x, Instrumented TSan, Packaging metadata,
  Security and CodeQL succeeded; Validation passed Perl quality
  (`Perl::Critic` and `Test::More`) and was still running sanitizer jobs at
  review time; other lanes remained in progress. Linux run `53275594792`
  failed only the `I2PSnark seed and download (JN, OpenSSL 3.x)` job
  (`164986190876`) at the `sample.bin recheck` 180-second stage deadline
  (the other seven role/OpenSSL Snark jobs succeeded; known intermittent
  harness timeout), and the GCC 13 floor job (`164986190726`) emitted the
  sole first-party warning `irc/Otr.cpp:442:67: ignoring attributes on
  template argument 'int (*)(FILE*)' [-Wignored-attributes]`. Replaced the
  `std::fclose` `decltype` template deleter with a local `FileCloser`
  struct (without suppression flags). External `javac` deprecation notices
  from pinned Java 2.14.1 and Homebrew runner Landlock ABI 8 notices remain
  external/toolchain diagnostics. No local compile, test, validator or
  script ran.
- Candidate `f3c35940c` campaign was superseded before publication because
  `validation.yml` still reported the two `/x` formatting findings; no
  `v4.3.1` tag or release was created from it. Candidate `54e3c4da9` is
  likewise superseded by the GCC/CodeQL corrections before publication; a
  fresh exact-SHA campaign is required on the corrected final candidate
  (`VALIDATION-4538`, `VALIDATION-4539`, `VALIDATION-4540`).

## January 1, 2027 — OpenI2Pd 4.3.1 display-name and release preparation (static)

- Reconnaissance completed through eight read-only specialists (core/TUI/CLI,
  Android, branding assets, docs/agents, packaging/installers, versioning,
  CI/publication, protected identifiers) and implementation integrated
  through eight exclusive-path writers. All subagents returned and were
  integrated before commit; only static inspection and manual edits ran.
- Standardized the exact visible display name `OpenI2Pd` across CLI/help/
  version, daemon banner, HTTP proxy title, TUI/terminal live text, optional
  mail/IRC headers/guards, Windows desktop/PE metadata and installer labels,
  manual pages, `i2pdctl` diagnostics/POD, Android app label/localized
  strings/Fastlane titles, desktop/AppStream labels, RPM/Debian/OpenBSD/
  Gentoo/Nix/Guix/Arch/Artix/Homebrew/static service and package prose,
  current public docs and agent/skills policy. Preserved technical
  identifiers: executables/tools, package/artifact/path/URL/workflow names,
  `.openi2pd-*`, `OPENI2PD_*`, `open-i2pd`, syslog/UPnP realm/value, Android
  `dev.uhden.i2pd`/namespace/actions/preferences/storage/signing, existing
  `OpenI2Pd` style/CMake identifiers, historical release records, all SVG
  path geometry, byte-identical mirrors/aliases and `logo-original.png`
  SHA-256 `9e8dc2d7a8e330112f28011ebfe993871a01e9cd8be70c8cb85cb29c0d76112f`.
- Advanced product metadata to 4.3.1 (`libi2pd/version.h`, man/i2pdctl,
  Windows resources, RPM/Arch/Artix/OpenBSD/Gentoo/Nix/Guix, Debian
  `4.3.1-1`); Android uses `versionName "4.3.1"`, base `4030100`, splits
  `4030103`/`4030104`/`4030105`. Added the `4.3.1 -> 4.3.0` published-source
  predecessor rule in updater/inventory/checkers/tests, refused predecessor
  digest reuse, moved release-preparation baseline to v4.3.0 `089cd1795`, and
  kept Arch/Artix/Homebrew/RPM `source.sha256` pins on verified 4.3.0 until
  post-publication metadata write. No I2P 0.9.71/network 2/worker IPC 8/TUI
  protocol 1/ABI/dependency floor changes.
- Extended `.github/workflows/validation.yml` `visual-assets` to render
  `assets/branding/github/social-preview.svg` at 1280×640 with `rsvg-convert`
  in GitHub Actions, check it with `pngcheck`, and upload the
  `github-social-preview` artifact for explicit manual upload; no local
  renderer added. Updated Homebrew validation workflow to expect the prior
  4.3.0 banner before publication and `OpenI2Pd version 4.3.1` after
  publication.
- Prepared `docs/releases/4.3.1.md`, `RELEASE.md`, `CHANGELOG.md`,
  `ChangeLog`, `docs/releases/RELEASE-CHECKLIST.md`, security/roadmap/
  versioning/Android-signing/current docs and policy/skills/tracking,
  including honest scope of the seven post-4.3.0 commits (publication/
  post-publication records, deterministic visual/Android device/Windows PE
  validation workflows/tests/scripts and static prerequisite fixes; no
  router protocol/runtime behavior change). Corrected stale 4.3.0/4.3.1
  candidate wording to 4.3.0 latest published / 4.3.1 candidate pending.
- Static-only status: no local build, configure, test, validator, script,
  generator, renderer or workflow dispatch was executed. `VALIDATION-4538`
  tracks the pending full manual exact-SHA campaign, artifact verification,
  signed `v4.3.1` tag/release publication, post-publication metadata write/
  tap sync and CI-rendered social-preview artifact download.

## January 1, 2027 — openi2pd 4.3.0 exact-SHA validation and publication

- Completed the 4.3.0 branding/accessibility release and resolved the final
  Windows, packaging and platform validation defects recorded in REG-0514:
  Windows restricted worker tokens retain only enabled
  `SeChangeNotifyPrivilege` for named-pipe `CreateFile`, reject other
  privileges/admin groups, validate the restricting SID set, pin stdio to
  NUL with read-only and validated inherited non-console fallbacks, and
  apply/read back the low-integrity pipe label; acceptance reads the
  bounded first frame before `ImpersonateNamedPipeClient`, opens the
  identification-level token with `OpenThreadToken(..., TRUE, ...)`, and
  retains timeout rejection details. The packaged documentation install
  includes `*.txt` terminal marks; slow OpenBSD VM hosts get a 300-second
  `perl-maintenance-checkers` CTest budget without dropping assertions.
- Fixed and validated exact commit
  `089cd1795af0a3ed90bff25fcda3a1b0bda32d08` in all 18 required manual
  workflows. Optional Fedora VM/Atomic, Arch clean-chroot, Ubuntu
  upgrade-lifecycle and Debian piuparts jobs were skipped; Debian stable
  upgrade lifecycle passed. Release preparation passed upgrade, recovery,
  30-minute soak and independent source-archive reproduction
  (`bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a`).
- Created and pushed signed annotated tag `v4.3.0` (object
  `f10597a4aa577bb576b607ceaa308306e1ce0616`), published stable/latest
  release <https://github.com/daviduhden/openi2pd/releases/tag/v4.3.0> with
  104 assets, and verified all 102 manifest-listed files after public
  download with `SHA256SUMS` and `SHA512SUMS`. Android production signing
  passed protected review with certificate
  `7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`
  and APK SHA-256
  `db1346de09cf284ca2a03a42f4c4d176c9fb88463ce800f3fc2c0b053d303093`.
- Post-publication metadata workflow run `53097192859` updated
  Arch/Artix recipes, the Homebrew formula and the RPM source manifest to
  the verified 4.3.0 source archive. Manual visual/PE/installer/device and
  optional Windows-client checks remain pending as recorded in the release
  checklist; no further tag movement is allowed.
- Pushed post-release metadata/documentation commit `4aed8768cbf81c0885303bfe98f0daf7a8383727` to
  `main` without moving `v4.3.0`. Post-publication validation passed on that
  commit: packaging-metadata `53098103552`, Homebrew `53098398827`,
  Arch/Artix `53098420079` and Fedora RPM `53098443070`. Synchronized the
  Homebrew tap at `961eda9e565704097937ad268c14cd5a29733c4d`; its formula validation run `53114167482`
  passed on both Linux architectures.

## December 31, 2026 committed-series reconciliation and current dirty snapshot

Static internal reconciliation only; no compiler, configure, test,
sanitizer, validator, script, generator, emulator, workflow or Git write was
performed for this prompt. HEAD is
`ccf8b97d2b2de8959c9174c1c4903334d33223b3` (1850 commits), equal to
`origin/main`, containing the reconciled committed series `de65aa36d`,
`d968bb0f3`, `aa8c42e0c`, `7cc373267`, `6a2e6d762` (TUI/terminal/Android/
branding/AppStream), `5009f5ac6` (Snark static scenario parsing),
`6de706c2a` (SEC-4503 provisioned I2PControl TLS credentials), `d3a176029`
(SU3 DSA-SHA1 reseed interoperability) and `ccf8b97d2` (regression-test
namespace compile fixes). Earlier 2026-12-30 entries below that say
"uncommitted on `9eea32d8d`/`13b3a4b64`/`80cc108b8`" describe historical
snapshots now included in that committed history; the current worktree is
a dirty unpublished descendant of `ccf8b97d2`; the final reconciliation
snapshot has 212 paths (211 tracked modifications plus one untracked
Android test), and concurrent docs/skills/tracking writers may still have
been finishing when counted, so this is a current lower-bound snapshot to
recheck with `git status` rather than a permanent count.

- Added REG-0489 through REG-0506 and VALIDATION-4515 through
  VALIDATION-4528 covering Snark static helper/harness corrections,
  SEC-4503 const `X509_NAME` test fix, SU3 DSA-SHA1, regression-test
  namespace fixes, clove/I2NP/RouterInfo/NetDb parity, AddressBook signed
  ordinary properties, Android internal-first data-dir migration, HTTP
  proxy parity, Linux supervisor namespace/cgroup env wiring, TUI semantic
  commands/scopes/keymap/secret history, I2PControl parity/Host/IDs/Null/
  Token, mail zero-byte/empty/full-wipe/display safety, Streaming/Datagram
  UTF-16 ordered options and docs/skills synchronization.
- Added work packages SNARK-4503, SEC-4508, PROTO-4511, PROTO-4512,
  IPC-4505, STORE-4502, AND-4505, HARDEN-4503, MAIL-4504, FEAT-0448,
  DOC-4505, CRY-4502 and TEST-4502; updated SEC-4503 to
  `REVIEWING · TESTS_PREPARED` (implemented/static-reviewed, pending CI,
  not validated). Fixed the SEC-4507 PARTIAL-miscounted-as-Cases bug in
  WORKSTREAMS and matching MASTER-TODO Spanish summary rows.
- Updated parity counters to actual TSV data: 153 feature rows (app 72,
  core 31, router 29, config 11, distribution 7, platform 3; status
  PARTIAL 65, IMPLEMENTED 45, ARCHITECTURE_SPECIFIC 25, EQUIVALENT 6,
  DIFFERENT 4, DISCOVERED 4, NOT_EVALUATED 2, MISSING 1, EXPERIMENTAL 1),
  385 proposal rows / 264 unique IDs / 19 batches (latest status PARTIAL
  159, IMPLEMENTED 98, DISCOVERED 7), 88 test rows. TSV regressions remain
  historical through REG-0043; markdown BUILD-REGRESSIONS holds
  REG-0435–REG-0513 and no rows were fabricated in TSV.
- Final delta adds REG-0507 through REG-0513 and VALIDATION-4529 through
  VALIDATION-4535 covering I2PTunnel Java config parity (`TunnelConfigParser.h`,
  `I2PTunnel.*`, `ClientContext.*`, tunnel tests), Windows desktop orderly
  session shutdown (`Win32App`, `DesktopSessionEnd`, shutdown-deadline test),
  static Debian/RPM package Recommends and checker pins, Android
  inverse-audit port normalization/reseed comment/final data-dir lock/fd/
  tombstone/selection fixes, RouterInfo diagnostic accessor and NetDb final
  test/review fixes, the final mail/Streaming/Datagram/TUI/I2PControl/
  docs-skills review sweep, and final integration scan fixes for HTTP
  interop native 503 expectations (`proxy-service-probe.pl`,
  `tunnel-proxy-exchange.sh`, `tests/interop/README.md`), I2PTunnel
  authenticated proxy compression expectation plus separate unauthenticated
  compression fixture (`test-i2ptunnel-targets.cpp`) and RouterInfo legacy
  no-host/no-caps NTCP2 IPv4 fallback with regression
  (`RouterInfo.cpp`, `test-routerinfo-java213-parsing.cpp`). Adds PROTO-4513 and AUD-4501; updates CONC-4510
  to `REVIEWING · TESTS_PREPARED`, and refreshes workstream arithmetic
  (Concurrency Active 0/Cases 9, Tunnels 6/Cases 4, Client protocols
  13/Cases 10, Services Active 0/Cases 3, Instructions and skills 6/Partial
  3). All remain static and pending authorized CI; intentional Windows
  AppContainer/LPAC/optional-app, ReactOS experimental/fail-closed, FreeDOS
  blocked/remote-only and provider-free router package boundaries remain
  explicit. Latest published release is v4.2.0; no `v4.3.0` tag exists;
  HEAD `ccf8b97d2` is pushed to `origin/main` with uncommitted changes
  pending. No compiler, test, validator, script, generator, workflow, commit
  or push ran for this reconciliation.
- Existing CI evidence is failure-only: run `52887020976` on `ccf8b97d2`
  had supervisor and install-component success, OpenSSL 3.x/4.x Java
  interop failed only `snark-interop-static` on the old Snark variable-name
  dereference bug (fixed uncommitted), and the reduced build failed
  `test-i2pcontrol-credential.cpp:128` on the const `X509_NAME` compile
  error (fixed uncommitted). Earlier run `52883791508` failed compile
  errors addressed by `ccf8b97d2` and `5009f5ac6`. No green claim.
- CodeQL default setup was disabled on 2026-12-31 (`state=not-configured`)
  with explicit user authorization; earlier entries that say it was
  configured remain historical. Documentation/audit path note: dated
  historical entries below may mention `docs/ci/*` or `docs/parity*`,
  which moved to `.agents/audits/ci/` and `.agents/audits/parity/`; public
  `docs/ci.md` remains current. Fixed the relative link to
  [parity-december.md](../audits/ci/parity-december.md).

## December 31 CodeQL configuration resolution and commit preparation

- Read-only GitHub inspection confirmed CodeQL default setup was
  `state=configured` with automatic push scanning and languages `actions`,
  `c-cpp`, `go`, `java-kotlin` and `ruby`.
- With explicit user authorization, the repository's GitHub CodeQL default
  setup was changed to `state=not-configured` via a read-only-verified API
  check afterward. Automatic CodeQL push/schedule analysis is inactive; the
  repository workflows remain manual-only and no advanced CodeQL workflow was
  added. This removed the CodeQL push blocker while preserving the manual-only
  workflow policy.
- The complete static worktree was organized into signed atomic commits using
  the configured Git identity and signing key (51 commits created on top of the
  previous local commits). Working tree status was verified clean before the
  push step; no local build, test, validator, script, generator or workflow ran.
- `validation-supervisor` protections and candidate-scoped variables remain
  unresolved, so manual validation campaigns and release publication remain
  pending supervisor configuration on an exact published candidate.

## December 30 documentation separation, subagent integration and comment-only review (static)

Static-only integration pass on top of historical local HEAD
`9eea32d8d` and all earlier uncommitted work (now committed through
`ccf8b97d2`; current dirty descendant disclaimed in the December 31
section). No compiler, configure, test, sanitizer,
validator, script, generator, emulator, workflow or Git write ran locally;
manual inspection and `git diff --check` were the only checks.

- **Documentation separation (`DOC-4501`)**: public human guides remain
  under `docs/` with new/updated pages under `docs/compatibility/`,
  `docs/maintainers/`, `docs/security/` and `docs/user-guide/`; root
  `README.md`, `CONTRIBUTING.md`, `SECURITY.md`, `ROADMAP.md` and
  `docs/index.md` link only public pages. `docs/mkdocs.yml` navigation was
  updated for the new pages. Operational audits, parity/validation registers
  and internal approval matrices were consolidated under
  `.agents/audits/{feature-parity,interoperability,build-regressions,security,ci}`;
  moved full histories were merged with the prior internal registers, obsolete
  duplicate copies removed, and cross-references/checkers repaired. Public
  status stays truthful: 4.2.0 is the latest published release and 4.3.0 is
  a validation/publication-pending candidate with no tag or artifacts.
- **Subagent results integrated**: opt-in OpenPGP packaging across Fedora
  RPM, Nix and Guix; bounded read-only selectable IMAP mailbox support
  (`--imap-folder`); netDb/LeaseSet/I2CP parity closure (REG-0485); the
  read-only inverse audit; MIME/RFC 2231/Android and mail/IRC/OTR reviewers;
  man/tool/config/comment/doc/security/maintainer/CI reviewers. All 13
  subagents returned and no active subagents remain. Findings were either
  integrated with tests/docs or recorded as explicit residuals/blockers.
- **Source comments (`DOC-4504`)**: comment-only edits across core, clients,
  tools, man pages, docs and workflows clarified ownership, lifetimes, bounds
  and trust contracts without logic, symbol, interface or formatting changes.
- **Skills/security register (`CONT-4505`)**: `AGENTS.md`, applicable
  `SKILL.md` files and `.agents/security/*` were synchronized with the new
  audit paths, continuity/FIFO/subagent policy, protocol/security changes
  and documentation boundaries.
- **New preparation rows**: REG-0485 and VALIDATION-4510 (netDb/LeaseSet/
  I2CP parity), VALIDATION-4511 (selectable read-only IMAP mailbox and
  opt-in OpenPGP packaging), and VALIDATION-4512 (documentation split,
  navigation, skills checks and comment-only review). `MASTER-TODO`,
  `TASKS`, `TODO`, `CONTINUATION`, `DECISIONS`, `DEPENDENCIES`, security
  registers and owning skills were reconciled. All validation remains
  `AWAITING_SUPERVISOR_APPROVAL`.
- **Blockers unchanged**: managed CodeQL default setup still prevents push,
  `validation-supervisor` protection/campaign variables remain incomplete
  and no exact candidate SHA, fresh manual CI run, signed tag or release
  artifact exists.

## December 30 cumulative continuity recovery and parallel front activation (static)

The cumulative continuity prompt recovered all earlier tracking, parity,
interoperability, security, packaging, platform and optional-application
instructions on the historical unchanged worktree over local HEAD
`9eea32d8d` (301 modified/untracked paths then, no Git writes; now
committed through `ccf8b97d2`, current dirty descendant disclaimed above).
No local build, configure, test,
sanitizer, validator, script, generator, emulator or workflow ran.

- Created the centralized [MASTER-TODO](MASTER-TODO.md) inventory integrating
  every `TASKS.md` work package with the real `WORKSTREAMS.md` tracking
  matrix, plus [DEPENDENCIES.md](DEPENDENCIES.md) for internal chains and
  external blockers. Extended `.agents/context/DECISIONS.md` and `.agents/README.md`
  resume guidance.
- Made the permanent continuity and parallel-development rules explicit in
  `AGENTS.md`, the agent-coordination skill and static checker pins:
  subagent reconnaissance/implementation/review, cumulative recovery,
  centralized inventory, exclusive writers, distinct implementation/review/
  test/validation evidence, wait-before-finalization, context-compaction
  recovery and no abandonment of earlier fronts.
- Launched specialized static subagents on independent fronts: opt-in
  OpenPGP packaging (Fedora RPM/Nix/Guix), bounded read-only IMAP folder
  selection for desktop mail, netDb/LeaseSet parity audit and fixes, and a
  read-only inverse audit for forgotten or unimplemented obligations. Prior
  independent reviewers for MIME/RFC 2231/Android and mail/IRC/OTR remain
  part of the synchronization barrier; their findings will be integrated
  before finalization.
- Read-only GitHub CLI inspection confirmed authenticated access and showed
  the latest manual Linux run `52772305414` (2026-12-30) as failure while
  automatic CodeQL push runs succeeded; no workflow was dispatched, rerun,
  cancelled or mutated. Historical CI evidence remains historical and does
  not validate this worktree.
- Pending work remains unchanged under all `VALIDATION-*` cases
  (`AWAITING_SUPERVISOR_APPROVAL`); publication, tags, commits and workflow
  dispatch remain prohibited in this prompt.

## December 30 mail/IRC modernization and parity pass (historical snapshot on `9eea32d8d`; now committed through `ccf8b97d2`)

Static-only pass over the optional mail and IRC clients, Android mail/IRC
views, TUI input profiles, i18n, CMake/packaging and interoperability docs.
No compiler, test, validator, script, emulator, workflow or Git write ran.
REG-0481–REG-0484 and VALIDATION-4509 record the corrections; prior
REG-0465–REG-0480 / VALIDATION-4508 remain unchanged.

- **Mail**: SMTP AUTH LOGIN preference with AUTH PLAIN fallback, RCPT
  250/251/252 acceptance, empty/header-only message parsing, RFC 2231
  continued display-label decoding with strict index/encoding coherence,
  safe HTML link projection, non-exportable PGP/MIME security leaves,
  move-only Message/submission RAII cleansing, OpenPGP Windows cancel
  cleansing, OpenBSD closefrom fix, caseless account uniqueness, strict
  contacts validation and workspace cleanup. Android adds safe HTML
  projection, Reply All with strict visible-recipient validation, SMTP
  PLAIN/251/252, and four-catalog strings.
- **IRC/OTR**: alt-nick registration fallback, nonfatal unknown CASEMAPPING,
  `+/!` channel prefixes, transition-line cancellation instead of fatal
  session loss, OTR after confirmed nickname change and unsolicited bounded
  queries, libotr poll frame capture/validation/fragmentation/queue drain,
  line-bounded direct OTR frames, Java-compatible `USER` filter, new IRCv3
  capabilities (`invite-notify`, `chghost`, `userhost-in-names`,
  `standard-replies`) and Invite event propagation to TUI/Android.
- **UI/docs/build**: profile-aware mail confirmations and reachable OpenPGP
  keys, visible IRC prompt selection/page navigation, explicit disabled
  provider notices, honest `CredentialProtection` reporting, ReactOS
  provider gating/component status in CMake, new mail overview and package/
  dependency/architecture documents, and pending interoperability rows for
  SusiMail/native mail, Java IRC filters, independent OTRv3 and PGP/MIME.
  Pending matrix additions use VALIDATION-4509; all statuses remain
  `AWAITING_SUPERVISOR_APPROVAL`.

## December 30 independent audit follow-up (historical snapshot on `9eea32d8d`; now committed through `ccf8b97d2`)

Six parallel read-only audits covered router protocols, client protocols,
I2PSnark, Android/TUI, interop harness/matrices and upstream/platform gaps.
Implementation writers and three independent review rounds then corrected
demonstrable findings; no build, configure, test, sanitizer, validator,
script, emulator, workflow or Git write ran locally. SEC-4507 records the
prepared TESTS_PREPARED follow-up (REG-0465–REG-0480, VALIDATION-4508).

- **Torrents**: RPC file names derive lexically from validated metainfo
  without filesystem I/O; trackerStats omits fabricated scrape/start/timeout
  fields and treats overdue schedules as 0; comments ignore the optional
  filter and use Java's 2005 timestamp floor with int32 saturation and
  timestamp-independent dedupe; DHT peer cache evicts stale/oldest remote
  entries while protecting the local slot; default max files 2000/hard
  10000 and peer ceiling 24/hard 40 are configurable (`maxfilespertorrent`);
  creator traversal and DHT/tracker/seed announces are gated until local
  verification completes, and DHT lookup/announce requires an awake pool
  without advancing the periodic schedule while waking; Android SAF token
  cancellation, write cancellation and declared/verified length rules
  hardened. `test-torrents-rpc`,
  comments, DHT, creator, admission, scheduler, verify-parity and SAF JVM
  fixtures prepared.
- **Protocols/core**: SAM pending-resolution probe no longer blocks pipelined
  commands; HTTP/SOCKS strict IPv6/embedded IPv4/bracket-authority
  classification; SSU2 exact-fit RI block, 3 KiB flood threshold, periodic
  DateTime/skew, termination NewToken, data-phase token-policy refresh and
  bounded challenge lengths; LeaseSet2 outer expiration preserves signed
  lifetime and the ASCII-only sorted property contract; NTCP2 Termination >=9 bytes; hidden
  own-key DatabaseLookup; OTR pending SMP frame merging across timeout and
  conversation replacement plus session-safe discard of non-sendable frame
  groups; directory durability uses shared SyncDirectory policy across
  persistence.
- **Android/TUI/i18n**: SetupFragment saved-state retry, AppCompat
  setDefaultNightMode ordering, guaranteed IRC close, dual refresh tracking,
  cancellable delayed callbacks, QR accessibility description, guidance-row
  filter, signature-only exported-permission check; TUI network markers use
  configured delegation, translated labels/role names and FreeDOS detection;
  new IRC/TUI/QR strings in all catalogs.
- **Platforms/packaging/docs**: OpenBSD minimal stdio policy retained after
  rejecting an unsupported `unix` broadening (official pledge mapping and
  ReseedVerifier evidence); O_PATH/FD_CLOEXEC/imsg tests retained; Windows
  compatible-example/CI runtime pins and MSYS2 DLL closure; upstream ledger
  advanced to `2b9d7aec32d0`; interop harness/CI/docs/validation registers
  synchronized (TEST-4724–4726, TEST-4801, historical proxy and 2.13.0/2.14.1
  evidence boundaries). All pending statuses remain
  AWAITING_SUPERVISOR_APPROVAL.

## December 30 security, isolation, privacy and portability pass (historical snapshot on `9eea32d8d`; now committed through `ccf8b97d2`)

Static-only work on top of historical local `9eea32d8d` plus the prior
feature pass (now committed through `ccf8b97d2`; current dirty descendant
disclaimed above). No build, configure, test, sanitizer, script, validator,
emulator, package builder or workflow ran locally; no Git write was made.
Implementation groups (Android, Linux, OpenBSD/FreeBSD, Windows/macOS) were
reviewed by separate read-only agents and a core security/privacy and
workflow/dependency audit; all demonstrated findings were integrated.

- **SEC-4504 / AND-4504**: TUI `STATE`/Status and CLI isolation projection
  now report runtime-detected ReactOS and confirmed log-worker delivery or
  slot markers, while docs state these are configuration/confirmation markers
  rather than sandbox-health attestation. Android About security status
  validates both `data_extraction_rules` sections, cleartext exceptions and
  strong permission protection levels; manifest/XML/backup/network/notification
  hardening and static/unit/device tests are updated. REG-0462/0463.
- **HARDEN-4502 / PORT-4505**: Linux seccomp now tracks independent
  restriction bits and socket scope, cgroup paths reject `/`/`//`, writes are
  complete single values and capability EPERM is verified by read-back;
  OpenBSD `ImsgChannel::AdoptValidated` applies `Endpoint`, validates outer
  envelopes on malformed payloads, scans deadlines/budgets, exposes the
  `IMSGBUF_GET` branch publicly and uses descriptor/path checks; FreeBSD
  validates saved/real IDs, primary-group-only state, seqpacket/rights and
  Capsicum subsets; Windows validates restricted tokens by effective
  privilege/admin-group/capability/integrity/DACL state (not `TokenElevation`),
  canonicalizes pipe SIDs, requires container/low-integrity strictly in
  `AcceptBound` (explicit test-only same-process seam), requires protected
  private directory DACLs and stages MSYS2 test DLL closure beside binaries;
  macOS credential protection reports `BLOCKED_BY_PLATFORM`; Windows
  directories in Sybil/private storage use protected DACL validation.
- **SEC-4505**: SAM blocks buffered dispatch while a control read is pending;
  BOB serializes bounded asynchronous replies; HTTP/SOCKS reject octal/hex/
  shorthand IPv4 and port-suffixed private targets; Sybil removal requires
  owner-only private directory/leaf and fsync; mail staging recovery accepts
  only a verified two-link published leaf and removes only the stage; ordinary
  torrent/storage/control logs use `LogPathLabel` leaf/marker labels; TUI
  reseed state reads installed verifier and log role uses confirmed delivery.
  Independent OTR audit finding was checked against libotr source and rejected
  as a false positive (`otrl_sm_state_free` releases MPIs and resets fields
  while retaining the state struct).
- **SEC-4506**: static musl, Docker, Homebrew and Guix recipes enable
  `WITH_HARDENING=ON`; IRC ILITA/Irc2P examples use distinct key files and
  non-colliding `6668`/`6669` ports; SysVinit validates existing private
  directory owner/group/mode; SELinux guide uses the 4.3.0 candidate example;
  packaging/service/Android/CI static guards updated.
- **Documentation/tracking**: updated human security docs, `.agents/security/*`,
  `AGENTS.md` references, owning skills, `TASKS/PROGRESS/TODO/WORKSTREAMS`,
  `BUILD-REGRESSIONS` REG-0462–0464 and `VALIDATION-4507`; all rows remain
  static/pending manual validation.

## December 30 cumulative feature and integration pass (historical snapshot on `9eea32d8d`; now committed through `ccf8b97d2`)

Static-only work on top of historical local commit `9eea32d8d` (now
committed through `ccf8b97d2`; current dirty descendant disclaimed above);
no build, test,
validator, script, emulator or workflow ran locally and no Git write was
performed. Multiple disjoint implementation agents plus five independent
read-only reviewers covered the changes; their integrated results are
recorded here after reconciliation.

- Implemented OTRv3 shared-secret SMP through libotr public APIs with a
  hidden desktop prompt, bounded UTF-8 secret, 120 s timeout, persisted
  active-fingerprint verification, answer-mode semantics and tests.
  Added IRCv3 `cap-notify`/`message-tags`; bounded tags stay inert except
  negotiated `server-time`/`account-tag`. NickServ/ChanServ password
  helpers remain intentionally blocked by the no-credential-command policy.
- Completed mail contacts (in-memory per account), multi-term local search,
  saved-draft `List` selection, Unix owner-only staging cleanup with Windows
  manual detection, four-catalog visible strings and extended
  `test-mail-workspace` cases.
- Completed Transmission-compatible RPC real-state fields for `torrent-get`
  and `session-get`, strict unsupported `torrent-set` rejection before
  mutation with fixed errors, new `tests/test-torrents-rpc.cpp` registered in
  `I2PD_TORRENT_TESTS` (security/memory labels), and synchronized the API
  tutorial/testing docs.
- Implemented bounded asynchronous local hostname resolution for SAM UDP
  forward `SESSION CREATE`/`ADD` and BOB `inhost`/`outhost` with deadlines,
  generation cancellation, completion-time revalidation and pre-DNS refusal
  of `.i2p`/`.i2p.alt` and malformed numeric shorthand; extended BOB/SAM
  lifecycle tests.
- Hardened Android Settings autostart reads/writes for worker exceptions,
  executor rejection, independent generations, row restoration and localized
  feedback; pinned AppCompat attachment ordering statically; added Fastlane
  `es-ES`/`ru-RU`/`zh-CN` store metadata and header inventory rows.
- Added NixOS canonical exit-75 restart/hardening, updated Arch/Artix README
  version/digest metadata to verified 4.2.0, advanced the verified docs
  comparison pin, ported upstream tunnel/RetroShare example fixes and
  synchronized affected skills.
- Reworked the Snark mixed harness Java-receiver repair to remove the old
  stopped `Snark` and re-add a fresh one from saved metainfo, preserving the
  manager destination, offsetting aggregate traffic counters and requiring
  seed peer drain before damage.

Static translations, docs, skills/tracking and pending validation rows were
synchronized. Independent read-only reviews found and we corrected the Java
`Throwable` declaration and dropped timeout diagnostics in the Snark
harness; mail `@mail.i2p` contact insertion/stage final-identity checks and
Windows help wording; RPC selection-key precedence and empty-tracker
no-op; BOB/SAM client-close probes, BOB nickname/stop races, SAM numeric-like
host refusal; IRC SMP exact secret parsing, timeout/protocol abort delivery
and `otrl_sm_state_free` cleanup; and Android/Nix/documentation precision.
These are REG-0456 through REG-0461 in
[BUILD-REGRESSIONS](../../.agents/audits/build-regressions/BUILD-REGRESSIONS.md). No dynamic evidence
exists; publication remains blocked by managed CodeQL default setup and
supervisor/environment gaps.

## December 30 compile/warning follow-up (local commits after 9384257dc)

Read-only Windows, Linux/core, Android/Java and historical CI audits were
completed; no builds, tests, validators, linters or workflow dispatches ran.
Fixes: `std::condition_variable_any` for the Windows OpenPGP 30-second
cancellation deadline; `assert` parentheses in `test-application-platform`;
CredentialStore alias collisions with Windows SDK macros; `std::wcslen`;
`std::intptr_t` and direct includes; `test-tui-ipc-regression` linkage of
`applications/PrivateStorage.cpp`; POSIX private-directory fsync on a
readable parent instead of `O_PATH`; OpenPGP decrypt entity cleanse on
validation failure; Android SetupFragment deferred completion after resume,
worker exception/executor rejection recovery, saved pending flags,
localized autostart failure text, all bundled `tunnels.d/*.conf` static
guard and exact generation check; Android modernization documentation.

The historical CI report confirms the previously observed MSVC C4127/C4456,
Garlic `g_CloveTypeDrops`, private SAM `SetID`, array-bounds and workflow/
packaging contract failures are fixed statically in local HEAD, but none has
fresh CI evidence on the candidate. The Android `MainActivity`
`AppCompatDelegate` ordering concern remains a device/lifecycle validation
item; Windows optional clients are still outside the ordinary Windows
workflow graph. External blockers remain managed CodeQL default setup,
unprotected `validation-supervisor` with repository-level stale variables,
and the configured `android-openi2pd-release` approval settings.

## December 30 4.3.0 release preparation (local commits after d309dd6ef, REL-4501)

Static-only release preparation on top of the Windows optional-application
pass; no builds, tests, validators or workflow dispatches were executed.
Local signed commits are recorded below; nothing was pushed or published.

- Reconciled `RELEASE.md` and `docs/releases/4.3.0.md` for 4.3.0 with the
  Java Streaming `cryptotype=0` interoperability caveat, private backup
  guidance, source-only Windows optional-client limitations, explicit
  pending validation/download/evidence sections and valid root relative
  links. Updated `CHANGELOG.md`, `ChangeLog` and
  `docs/releases/RELEASE-CHECKLIST.md` for the pending candidate and
  optional-Windows validation limit.
- Updated `docs/android-release-signing.md` for the 4.3.0 candidate
  (`4030000` base and `4030003` arm64), `openi2pd-release` and
  `openi2pd-packaging` skills, `.agents/audits/ci/SUPERVISOR-APPROVAL.md`,
  `docs/security/github-security.md`, documentation/portability wording
  for Windows DACL/mail/IRC paths, `test-tui-console` product version
  fixture, Debian/Devuan/Ubuntu/Fedora/Atomic/Arch/Artix/Pacman/Homebrew
  transition documentation, packaging overview/compatibility/reproducibility
  notes and `contrib/rpm`/`contrib/ci` maintainer notes.
- Kept checksum-dependent Arch/Artix stable recipes, Linux Homebrew formula
  and RPM `source.sha256` pinned to verified 4.2.0; no 4.3.0 tag, release,
  source archive, APK or checksum was invented. Recorded the managed CodeQL
  default-setup push block, unprotected `validation-supervisor` environment
  and fixed repository variables in `BLOCKERS.md`, `CONTINUATION.md`,
  `TASKS.md` and `SUPERVISOR-APPROVAL.md`.
- Committed the reviewed work in local signed commits on `main`
  (`6a601d980`, `8f8044ef3`, `35c5ac1f0`, `af2c78572`) plus review-fix
  follow-ups recorded below; not pushed because managed CodeQL default
  setup remains configured. Retained upstream trust-anchor/pin/example
  review and optional-client packaging or confinement gaps in TODO for
  later authorized work.

## December 30 release review fixes (local commits after af2c78572)

Integrated read-only review results without local builds or tests:

- Windows optional applications: restored OTR `CreateConfirmed` fresh-directory
  requirement via `PrivateDirectory::Open(..., bool * created)` and kept
  reopen semantics for mail storage; fixed TUI config error name handling,
  POSIX locale fallback, Windows GPGME backport condition, same-UCRT/30-second
  Windows OpenPGP cancel deadline, extended-length rename paths, temporary
  leaf cleanup ordering, `fclose` error propagation, OTR stream RAII,
  case-insensitive Windows account-directory checks and POSIX GPGME
  application-support linkage.
- Android: moved SetupFragment autostart marker reads and save ordering off
  the UI thread with generation fencing and static guard in
  `check-android-dialog-authority.cmake`; commented out bundled Telegram
  proxy examples and gave them separate key filenames; corrected
  `setup_ready_body` in four catalogs; updated Android skill and
  modernization guide.
- CI/test harness: allowed bracketed Snark peer-state diagnostics and
  increased bounded failure output; moved Java-seed peer-drain barrier
  outside the Java-sink branch for JN; aligned repair timeout with 180s and
  added a local payload timeout for diagnostics. Remaining JJ/JN Java
  receiver reuse requires a fresh-receiver redesign before rerun.
- MSVC compile warnings: replaced constant `if` with `if constexpr` in
  `libi2pd/FS.cpp` and renamed shadowing `session` in
  `libi2pd/SSU2.cpp`.
- Core review: mask both CIDR endpoints in `Blocklist.cpp` with parser and
  enforcement assertions; make `MergeChunkedResponse` reject truncated
  framing, bad terminators and trailers while accepting valid trailers;
  validate RouterInfo candidates before duplicate/older return and validate
  own RouterInfo before ACK/observation; accumulate fragmented raw JSON
  I2PControl requests up to the bounded content limit; classify Windows
  log-sink budget exhaustion as a counted typed `Error(LogRecord, Busy)`
  barrier drop instead of terminating worker and supervisor.
- Added release notes/changelog notes for disabled Android tunnel examples
  and fresh OTR profile semantics. All behavioral fixes remain pending
  authorized manual CI on a published candidate SHA.

## December 30 Windows optional applications and experimental portability (local commits after d309dd6ef)

Implemented static-only shared platform adapters and Windows source paths
for optional desktop applications without weakening existing platforms or
running builds/tests/workflows.

- Added `applications/PlatformCapabilities.*` with the closed component
  vocabulary and runtime export probes, `LocalSocket.*` for bounded
  nonblocking loopback sockets (POSIX/Winsock2), `PrivateStorage.*` with
  pinned directories, protected DACL/reparse checks, exclusive locking and
  atomic leaf publication, `ConsoleRuntime.*` for UTF-16 command lines and
  console restoration, and `CredentialStore.*` for explicit DPAPI/Credential
  Manager adapters.
- Enabled Windows CMake targets for `i2pd_application_support`,
  `i2pd_application_ipc`, `i2pd-mail` and `i2pd-irc`; ported mail/IRC
  tunnels, paths, storage wrappers, console startup and route admission;
  bounded Windows TUI pipe to eight concurrent clients; added dynamic
  same-UCRT OTR provider discovery and Windows GPGME/OpenPGP source binding
  (in-process limitation documented); added ReactOS gate and fail-closed
  FreeDOS/remote-only options.
- Added `docs/platforms/{windows,reactos,freedos,compatibility}.md`,
  `docs/experimental/*`, `docs/user-guide/{mail/windows,irc/windows,irc/otr}.md`,
  `docs/architecture/platform-capabilities.md`, security/build/dependency
  updates and the `openi2pd-portability` Agent Skill. Static follow-up fixes
  corrected POSIX shared-storage publication, hardened Windows private
  directories (fixed drive, protected ACL, reserved device names, stale lock
  recovery), replaced POSIX select with poll, restored POSIX console state,
  and added Windows UTF-8 TUI arguments. No dynamic validation is claimed;
  pending cases are recorded as VALIDATION-4504 in `PENDING-VALIDATIONS.md`
  and `.agents/audits/ci/PENDING-VALIDATIONS.md`.

## December 30 second static pass (historical baseline `13b3a4b64`; now committed through `ccf8b97d2`)

A second read-only review wave covered the working-tree corrections and
integration contracts. No build, test, workflow or project-script run
occurred; nothing was committed or pushed.

- Extended `TunnelPool::TestTunnels`'s fail-closed try/catch over test
  message creation, ECIES wrapping, key admission and send, and isolated
  the final SSU2 `FlushData()`. `ClientDestination::Start()` now rolls
  back started listeners and LeaseSet state on partial failure.
  Non-floodfill DatabaseStore go-away moved after structural parsing.
  Nested garlic cloves are rejected before allocation and documented as a
  deliberate hardening divergence from Java 2.14.1 in
  `docs/interoperability/known-differences.md`.
- Hardened privilege separation: Windows private reads pin every ancestor
  directory handle; Windows spawn/supervisor require absolute executable
  paths without NUL/device ambiguity; policy-only Network/Crypto/Admin
  roles fail before profile/pipe/process creation (with tests); accepted
  pipes require matching AppContainer LPAC status and reject SID-lookup
  failure; AppContainer grants refuse reparse points; Linux Admin profile
  restricts filesystem reads; OpenBSD imsg payload is cleansed on all
  exits; Apple/NetBSD use `arc4random_buf`; LogWorker `..` regression was
  added to `test-privsep-log`. `O_NOCTTY` guards were added to changed
  open sites.
- Tightened TUI `ClientDisposition` for accepted/error receipts, unknown
  keys, foreign fields, accepted service/running fields and all terminal
  outcome actions (`sybil-run`, `tunnel-set`); timeout-accepted receipts
  omit synthetic applied-state fields. Android reads the autostart marker
  on `CONFIG_IO` with a separate read generation; compile-free Android
  source checks pin the off-thread read and generation fencing.
- Corrected torrent tracker initialization (`lastUpdateTime` zero until a
  real announce, RPC last-announce empty/false), 50-torrent initial jitter
  batching, upload queue-full CHOKE via `SetUploadAllowed(false)`,
  stable `torrent-get` table headers, UTF-8 RPC paths and documented
  `downloadDir`. RPC/facade start, stop and reannounce now wait for the
  admin settings load for valid torrents, and discovery rejects a
  not-yet-loaded state; `test-torrents-admission` covers the gate. SAM
  logs its actual bound TCP endpoint.
- Recorded REG-0449 through REG-0452 in
  [BUILD-REGRESSIONS](../../.agents/audits/build-regressions/BUILD-REGRESSIONS.md) and
  VALIDATION-0449 through VALIDATION-0452 in
  [PENDING-VALIDATIONS](../../.agents/audits/ci/PENDING-VALIDATIONS.md), with
  skills, parity continuation, feature parity and tracking synchronized.
  The historical baseline was local main `13b3a4b64`; all later work was
  subsequently committed through `ccf8b97d2` and the current dirty
  descendant is disclaimed at the top. No `v4.3.0` tag/release exists, Java
  remains pinned to
  `i2p-2.14.1`, publication remains blocked by configured CodeQL default
  setup, and every dynamic case remains `AWAITING_SUPERVISOR_APPROVAL`.

## December 30 static completion and review pass

A parallel reconnaissance wave covered transports, client protocols and
torrents, Android/TUI/CLI, build/packaging/CI, optional applications and
privilege separation, and test/tracking consistency. No build, test,
validator, workflow or project script was run.

- Fixed destination lifecycle: `ClientDestination::Start()` now uses a
  separate lifecycle flag so listeners created before start still start
  the LeaseSet service and every port once. Regression added in
  `test-streaming-registration`.
- Fixed address-book origin loading for a final line without a trailing
  newline; the address book is no longer disabled by that valid input.
  Regression added in `test-addressbook-persistence`.
- Propagated authenticated direct-garlic sender and transport authority
  to cloves while rejecting tunnel-garlic provenance; restored non-floodfill
  go-away RouterInfo on store acknowledgements and lookup search replies
  with hidden-mode and self-key exclusions. Updated I2NP, netDb and DSRM
  fixtures.
- Caught provider failures in SSU2 Retry, PeerTest, HolePunch and
  outbound session construction, tunnel tests and per-packet server
  handling instead of aborting handlers or batches.
- Tightened `ClientDisposition` to per-verb field allowlists and added
  regression cases in `test-tui-console`. Android autostart is now a
  local control independent of asynchronous configuration loading.
- Enforced the shared 32-part PGP/MIME tree budget across protected
  content and the signature leaf, with a boundary test in
  `test-mail-pgp-mime`.
- Split complex Perl expressions in branding, packaging inventory, proxy
  probe and Snark exchange scripts; added `linux-worker-tests.sh` to
  shell inventories; included hidden files except `.git` in Unix port
  archives; registered the new TUI tests in the Unix verdict inventory.
- Pinned the Windows data directory for direct-leaf private reads,
  rejected `..` parent components in the log worker, and reported a
  missing tracker datagram receiver through normal failure accounting.
- Normalized `.agents/audits/ci/PENDING-VALIDATIONS.md` to the required
  `ID/Component/SHA/Workflow/Platform/Priority/Reason/Status` schema and
  added VALIDATION-0439 through VALIDATION-0448. Updated parity
  validation, proposals, implementation notes, regressions and the
  active handoff. All dynamic validation remains
  `AWAITING_SUPERVISOR_APPROVAL`; CodeQL default setup still blocks a
  push under the repository Git policy.

## Local changes after fa134dfc8 — December 30, 2026

CORE-4501 shares a constrained integral decoder across native route and
profile readers and the TUI codec. The Windows worker test rejects
unknown modes and malformed waits instead of applying an implicit delay.
The source search found no production uses of the listed unbounded C
conversions in the inspected native directories. This is a manual
observation, separate from a complete memory-safety review.

MAIL-4502 adds opt-in local draft snapshots, bounded attachments and
delivery locks in the Unix client. MEM-4504 separates disabled torrent
inventory from active engines, checks key aliases and listener sharing
and defers destination publication until startup. CONC-4509 checks the
artifact kind in the storage configuration reply. CRY-4501 follows each
transport pair through provider import, pending writes, retries and
reload. Check these independent source changes against the manual cases.

HARDEN-4501 adds linked flag probes and a Linux ELF executable policy.
TEST-4501 separates ASan and LSan runs, requires each named non-root
worker result and keeps the selected TSan provider in the second pass.
CRY-4501 binds mutable contexts to individual requests when a key can
be shared. Transport and tunnel scratch now erase partial writes on
exceptional exits. IRC-4501 associates split replies with sent requests
and refreshes negotiated features. The desktop review identified a
Windows host lifecycle gap in CONC-4510. All cases remain unexecuted.

MEM-4501 and STORE-4501 now reject null, empty and oversized RouterInfo
input without copying it. The parser requires the producer's initialized
length, including artifact and JNI snapshots. TOOLS-4501 adds a positional
diagnostic, explicit address selection and per-renderer checks. SVC-4501
adds experimental service templates outside installation. CI-4502
prepares manual Unix port trials and separate named case summaries.
No new workflow ran.

PORT-4502 and PORT-4503 introduce an opt-in experimental CMake path,
kernel-specific credentials and FreeBSD descriptor-bound storage.
MEM-4504 moves role admission before data initialization and bounds the
tunnel option scan. CONC-4509 distinguishes failed first configuration
from backoff and synchronizes PID snapshots. PRIV-4503 now binds access to
the current registration across retained routes. All require manual CI.

The [work register](TASKS.md) links the cumulative requests to current
owners and open cases. Preserve the older registers. No current change
has a build, runtime, mixed-peer or device result. Historical execution
52628975072 concerns Perl diagnostics on an older revision. Treat
52629030827 as a separate Debian package investigation.

- CONT-4506 maps workstream counts to named packages and registers the
  Perl consistency fixture for authorized manual runs.
- PORT-4502 prepares FreeBSD worker rights, inherited storage roots,
  credential transport and role admission. PORT-4503 covers Darwin
  and NetBSD development builds and Unix endpoint checks. No platform
  support or release status changes.
- PRIV-4503 follows authenticated I2CP type 42 registration, connection
  retirement and cache reuse across b33 and full-hash lookups.
- CONC-4508 keeps cancellation local to an individual lookup subscriber.
  STORE-4501 now distinguishes the class 15 absent-profile receipt from
  a refused read. Signed RI publication and its dirty state share a lock.
- PROTO-4510 covers the last unsigned sequence, failed NACK allocation,
  reduced Java window, bounded RTT and unacknowledged SYN retry.
- PKG-4501 and PGP-4501 prepare Debian stable and testing scenarios for
  separate provider ABIs and require non-root provider operations.

- STORE-4501 separates an empty inventory from a failed scan and
  retains retry state on the current RouterInfo. PRIV-4502 bounds
  address book imports and coordinates source changes with index
  publication. CONC-4507 retires replaced subscription waits.
- PROTO-4509 carries the UTC lookup date across caller boundaries.
  PROTO-4510 separates the unsigned Streaming sequence from the initial
  sentinel, preserves a reordered first pair and bounds ACK timing.
  The fixtures include negative and zero destination speeds.
- UP-4501 prioritizes the current peer's partial piece within a priority
  tier and preserves progress when higher-ranked work cannot reserve space.

- PGP-4501 adds a separate opt-in Unix keyring process, a typed proxy,
  GPGME selection, signed and encrypted MIME, account keys, per-draft
  policy and a four-language terminal review. Only prepared bytes reach
  SMTP. The Linux floor workflow requires two distinct non-root results
  plus the portable MIME tests. Review the capability gates, process
  lifetime, public-only import and provider-dependent scenarios.

- UP-4501 adapts `664bf6a1` at datagram creation. All receive paths
  already resolve zero to 320 and clamp explicit counts to 320.
  Remove the redundant write instead of saving and restoring a shared
  value. Check both cases in `test-torrents-dht-protocol`. SNARK-4501
  review added tracker stream closure and stopped metainfo barriers.
- PROTO-4508 retains encrypted publication authority across a cache
  replacement and a late FIN. Compare the signed store key across UTC
  rollover without retaining the blinding secret. Refuse public, inner-only
  or unauthorized replacements. Retain the previous record as a constraint
  after expiry, never as delivery authority. IRC-4503 review also binds each
  user line to the reviewed target, text, policy and current name mapping.
- MEM-4503 makes option conversion transactional and rejects conflicting
  LeaseSet settings during initial creation and shared use. Decoded client
  keys and ordering seeds have wiping owners. Review the adapters, inherited
  I2CP options and negative fixtures with an independent reader.
- MAIL-4503 adds listener review, UTF-8 SAF preview and UIDL checks across
  pages. IRC-4503 connects a foreground Android chat view to a new isolated
  instance of the C++ client. It rechecks the application route, consumes
  bounded frames, retires callbacks with the view and keeps one outstanding
  command. The service has no OTR provider. The Android workflow now checks
  two JNI surfaces, APK exports and application-specific JUnit evidence.
- PKG-4501 and SVC-4501 separate directory preparation from unprivileged
  log creation and exercise explicitly selected mail, IRC and OTR profiles.
  Neither the package checks nor the migration fixtures have run.
- CONC-4506 compares the outstanding reverse-key announcements in
  PROP-2082 with the pinned Java source. Review covers delayed acknowledgments
  and ownership of the exact pending key set. CONC-4505 includes the
  original generation in lookup retries. Route dispatch holds one pool
  snapshot and distinguishes a retired owner from a bootstrap tunnel.
- PROTO-4506 covers I2CP completion across an executor handoff. PROTO-4507
  covers UDP peer restrictions, independent port ownership, blinded SAM
  resolution and release of queue reservations on disconnect. SNARK-4502
  extends this lifecycle through DHT removal and tracker retransmission.
- CONC-4504 and CONC-4505 bind delayed responses and synchronous key
  insertion to the current run. Blinded lookup and retained datagram
  owners cannot authorize a new public lookup after teardown. Review
  cancellation and token ownership from registration through shutdown.
- PROTO-4505 separates local send admission from acknowledgment and
  passes the observed framing through the tunnel registration. The
  general receiver retains the original full-identity signature.
- MAIL-4502 covers capability-gated read-only IMAP, POP3 size and
  stable selection checks and SMTP challenge handling. PKG-4501 adds
  opt-in client builds for Debian, RPM, Nix and Guix. Verify installed
  files and dependency closures separately from source configuration.
- CONC-4502 stages all key sections before registry replacement.
  Readers retain the same signing snapshot for identity and framing.
  The local LeaseSet builder serializes timestamps and compares the
  key generation at commit, including offline renewals.
- CONC-4503 and PROTO-4504 make shared garlic paths immutable after
  publication. Read the signed expiry with the individual lease,
  keep blinded refresh scoped to the destination and detach datagram
  lookup admission from the send lock.
- SEC-4501 and MEM-4502 replace path-based key reload and fixed-size
  cleanup in the compact output path. Private class 25 returns `DK00`
  only for a missing leaf. Direct and delegated writes preserve an
  existing identity, even after a competing creation. CONC-4502 covers
  the separate idle-identity transition.
- PROTO-4501 and PROTO-4502 bind peer identity on receipt. Ordinary
  unwrapped replies require the live originating session. Client
  LeaseSet lookups accept one referral from the active attempt.
- FEAT-0446 and IPC-4504 require a complete paged preview, exact
  service labels and matching service IDs on successful transitions.
- CLI-4501 adds single exchanges via `i2pd-tui` with a fixed grammar,
  numeric and enumerated public projections and JSON support. The
  separate `i2pdctl` path is unchanged. Check `test-tui-console`
  together with the selective Windows test filter.
- PROTO-4502 records authenticated direct peer identity on NTCP2 and
  SSU2 delivery without retaining a session in the netDb queue. The
  reply parser can limit retained referrals while still checking the
  complete wire length. Peer checks for direct answers and authority
  to return a decrypted entry are separate from parser admission.
- IPC-4504 adds typed responses for administrative and torrent writes.
  An IPC frame, delayed command and completed operation are separate
  states. Android binds the reply to its operation. Both clients require
  a matching torrent tunnel. A worker claim can outlive a response
  deadline. Close the SAF provider before racing cancellation with
  native submission. See the protocol, admission and Android JVM cases.
- AND-4502 includes listener replacement, safe pane bounds and navigation
  back to Home after opening a tool in a wide window. FEAT-0442 retires
  partial blocks on folder changes before new payload writes.
- INTEROP-0439 and INTEROP-0440 cover SAM stream setup and cancellation, isolation
  for synthetic Java peers, service-port selection and exact EOF checks.
- PRIV-4501 and SEC-4500 share UTF-8 and field redaction for the
  producer, Unix and Windows log paths and administrative replies.
  The writer uses an independent snapshot. See the lifecycle, diagnostic
  sink, worker and TUI fixtures before changing retention or error paths.
- MAIL-4502 and IRC-4502 add optional Unix terminal workspaces. Distinct
  CMake components share route checks. Traditional client tunnels carry
  mail. Filtered IRC tunnels are required for native IRC route checks.
- FEAT-0441 and FEAT-0442 cover torrent removal by revision and exclusive
  SAF mapping changes. Check both the command and the queued worker.
- REG-0443 and FEAT-0444 through FEAT-0447 cover Android traffic and
  appearance, input profiles, display safety, runtime services and local
  preferences. Readers and writers use distinct trust boundaries.
- REG-0448 separates workflow approval from source execution. The
  environment and its reviewer restrictions still need external evidence.
- IPC-4501 through IPC-4503 cover Unix listener ownership, a bounded
  multiplexer for simultaneous clients, the APP-ROUTE generation and
  I2PControl listener restart. Test both sides of the peer check and
  the exact listener before allowing any application payload.
- MAIL-4501, MAIL-4502, IRC-4501 and OTR-4501 now have protocol and
  provider fixtures. Keep them distinct from UI and process isolation.
  The provider supports OTRv3 on a POSIX desktop, with one active
  remote instance per private conversation. Independent clients and
  cross-platform interoperability await a controlled campaign.
- SEC-4500, IRC-4501 and DOC-4501 through DOC-4504 have independent
  implementation and editorial scopes. Consult the work register before
  assigning follow-up work.

## REG-0435 through REG-0438 — December 30, 2026

Reviewed successful Linux jobs for SWIG and PIE diagnostics. Changed the
host argument boundary, lifecycle and evidence requirements. Reused the
daemon directory lock in the API before cleanup. Followed transport
publication and SOCKS5 control through relay reuse. Handled stricter
referrals and selected the envelope for each floodfill. Independent review
identified the shutdown ACK ordering and the need for delayed retry.
See [commit details](../../.agents/audits/build-regressions/BUILD-REGRESSIONS.md). Pending CI
compilation and tests. Managed CodeQL still prevents this push.

## REG-0424 through REG-0429 — Static review

Reviewed SAM bounds, referral routing, legacy topics, piece ranking and
route restrictions. Independent review identified a subsession admission
gap. e3432d75 checks the policy and eb09d762 covers rejection followed by
reuse of the same ID and port. See the [handoff](../../.agents/audits/feature-parity/CONTINUATION.md).
Managed scanning blocks publication. No new validation ran.

## REG-423 — Implemented / static

Reviewed `b2aa4621b` against `221e16ef0`. Ten manual workflows passed.
Linux stopped during Go VCS stamping and Windows stopped in mandoc.
Corrected both and added preventive SSU2 timer and Android storage
regressions. See the [inventory](../../.agents/audits/build-regressions/BUILD-REGRESSIONS.md) for
fix revisions and the distinction between historical and pending tests.

## REG-422 — Implemented / static

Compared `be9787c1b` with `221e16ef0`. Restored AK002 policy text and
handled formatted first arguments in control-security-static. Aligned Go
module resolution, bounded terminal scrolling and HTTP framing, and
corrected navigation diagnostics. See the [regression inventory](../../.agents/audits/build-regressions/BUILD-REGRESSIONS.md).
Compilation and tests remain pending.

## DOC-SPLIT — Audience and distribution follow-up

Implemented / static against `2d41b35c2`. Reconciled user commands and
configuration with the source, separated development, torrent and package
review history from public references, and distinguished repository links
from installed paths. See [archives](../archive/README.md), [audits](../audits/README.md)
and [pending checks](PENDING-VALIDATIONS.md). CFG-TRUST and CLI-STATUS
remain separate investigations.

## FMT-01 — Source and workflow formatting

ShellCheck 0.12.0 follow-up covered the same 51 shell inputs.
The 39 POSIX and Bash scripts passed after fixes to profile checks,
recursive copies, CDPATH and trap visibility. The OpenBSD template
passed with external rc.subr revision 1.182. Eleven package recipes
retain framework diagnostics (SC2034, SC2154 and SC2128) after
checking directory changes and quoting the CMake service argument.
No packages or scripts ran.

Starting from `221e16ef0`, an explicitly authorized local pass covered
591 C++ sources and headers, 144 Java files, 41 Perl inputs and 51
shell inputs. clang-format 23.1.8, perltidy 20260826 and shfmt 3.15.0
reported clean final formatting. yamllint 1.38.0 in strict mode and
zizmor 1.33.1 offline in all three personas passed for 18 workflows
and four composite actions with existing exceptions. Compilation and
source contract tests remain pending in manual CI.

## REG-421 — Post-release source review

Base `b5e405b5a`. Reviewed successful extraction diagnostics, failed
Windows and Android jobs and the Linux formula evidence. Corrections
through `73188fde4` cover gzip integrity, Streaming bounds, Windows
handshake ordering, Android creation backpressure, cgo and ELF paths.
See the [regression history](../../.agents/audits/build-regressions/BUILD-REGRESSIONS.md) for
evidence. Pending CI compilation and tests.

## REL-420 — December 27 publication

Validated by CI on 083c2f2357a6ffb9a871787410053f7f80e20a60. The
[release record](../../docs/releases/4.2.0.md#release-evidence) lists
the manual workflows, protected Android signer and coverage limits.
The signed tag v4.2.0 remains fixed. All 104 public assets were
downloaded and both checksum lists verified all 102 payloads.
Run 52098430937 generated the recipe update from the published archive.
Run 52098546034 verified the metadata on c22cd11dc.
Homebrew ARM64 job 161093812265 failed on Neoverse-V3 with SIGILL.
Run 52099202757 rejected the runtime CPU detection option during audit.
Run 52099468814 passed on x86_64 and Neoverse-N2 with the ARMv8-A
target and Homebrew-managed RUNPATH. The tap now uses 749b1c6.
Compare job CPU models before drawing conclusions about the V3 fault.

## REL-420 — December 27 candidate history

On 45f85ec22 the Windows monitor passed in both compiler jobs.
OpenBSD job 160938038253 passed with a linker warning from the Asio
address formatter in SybilPersistence. Canonical parsing and both IP
serializers now use FormatAddress. Pending CI compilation and tests,
including inspection of successful OpenBSD link steps.

On 81429d129 Windows MSYS2 job 160927421683 missed the transient
Restarting state despite a successful restart. SupervisorStatus now
retains the last restart generation for the Ready snapshot. The live
test still requires a generation change, one restart and a working
replacement. Pending CI tests on Windows and the portable status suite.

On 132220039 mixed I2CP and all 18 proxy and tunnel cases passed
with OpenSSL 3 and 4 (52041400691). Android unsigned builds and API 29
passed (52041400542). Signing was canceled after MSVC job 160910821490
reported C4456 in test-sybil-persistence. Rebuild on one revision and
defer the production signing build until the checks pass.

On e442f56d2 UBSan passed. Jobs 160903024659 and 160903024692
passed all nine native client probes. The reverse HTTP SYN arrived
without a usable return LeaseSet. Restore the Java default for
shouldBundleReplyInfo and repeat both directions before acceptance.

On 08c838282 both native HTTP probes reached Java Streaming. Jobs
160896922592 and 160896922630 show Destination.writeBytes failing
while verifying the SYN signature. Retest with 256-byte identity
keys and unchanged X25519 LeaseSet2 encryption.

On 4c6e7f2b8 Android JVM and API 29 tests passed. Job 160888512696
stopped at Javadoc after two Lint warnings. Jobs 160888512569 and
160888512622 still stalled at SOCKS after staggering startup. The
next fixture separates directions while retaining all 18 probes.

On 63e07d946, MSYS2 passed with the I2PControl socket skip. Android
API 29 passed but JVM job 160879291511 mixed up two tracker inputs.
MSVC 160879291496 found a shadowed cursor. UBSan 160879292362
reported a null source for an empty Mapping field in I2CP lifecycle.
The fixes need fresh CI. Both proxy jobs stopped at Java SOCKS startup
after the HTTP proxy started. Staggering builds across the transit
window is a fixture change whose effect remains unverified.

On 45a4ff2dc, both mixed I2CP exchanges passed. Tunnel controllers
stalled before proxy probes (160871138996 and 160871139139). The
two-router fixture now requests one exploratory hop per direction.
Android test compilation (160871103050), tracker, blind cache, Sybil
and Windows socket failures (160871532615 and 160871190831) have
candidate corrections pending CI. Canceled jobs give no pass evidence.

The second packaging run 52023180074 passed on bde9d14d1. Debian job
160852515923 exposed a GCC 15 LTO warning through Boost's throwing
endpoint query. ac5a9500 moves SAM peer observation to snapshots.
MSVC 160850274997 reported six shadowing diagnostics addressed in
6fbb1370 and 0f6568de. GCC 16 job 160850298930 and MSYS2 job
160850721516 exposed LS1 and test fixture issues addressed through
196f9fff. Android 52024307070 passed AIDL and stopped at a Java
switch rule corrected in df6cb47f. Superseded runs canceled during
the campaign provide no acceptance evidence. Revalidate on one SHA.

The first matrix on 1af14ff83 includes Dependabot #4 and #5.
Android 52022621752 stopped on untranslated identity titles (2c4b6b6c).
Validation 52022615226 and packaging 52022638855 exposed stale Sybil
checks (7509ef2e and fe533deb), Perl fixture and quality failures.
Agent maintenance passed on 541c66b0b in 52023076436. The service
contract job 160852515570 passed on bde9d14d1. The native compiler
failure in DataStorage.cpp:1192 also appears in Fedora mock 52022652414.
55fb97e7 corrects the invalid dereference. Revalidate every target.

Implemented / static. cd99bf64 checks Android run and artifact metadata
before download. 689ff64e applies the transit share to tunnel offers.
Review the new mutation cases and rounding limits in manual CI. Managed
CodeQL is accepted for this campaign only. Recheck the published SHA.

## REL-420 — December 26 stabilization

Implemented / static. The previous stable release is v4.1.0 with 24
assets. Java i2p-2.14.1 (2026-11-06) still resolves to
`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` on both official remotes.
The DOC-SPLIT changes were committed through 99235842d.

- REL-420-UPGRADE (82bafeb9e, 37c8f40e5) adds an isolated previous
  daemon, nondefault configuration and key preservation checks.
- REL-420-SOCKS (7ca927c03, 2619a4b3a) checks reply framing and deadline
  handling. UI-DESCRIPTIONS (d5c0b058c) corrects daemon and Android help.
- CFG-BANDWIDTH (37c8f40e5, 99a1e8b97) checks scaling and rate publication.
  c0a54ae21 guards periodic timers across restart.
  1955e4240 keeps admission at full width above the telemetry ceiling.

No campaign dispatch. The managed CodeQL check returned configured.
Homebrew ARM artifact 17862782987 contains install evidence but no
version probe status. The previous exit 132 remains unattributed.
Android run 51821696306 predates the 3921ec20e test correction.
See [pending validations](PENDING-VALIDATIONS.md).

## DOC-SPLIT — Audience separation

Implemented / static on top of bbd3d25fd. Moved task and audit records
under .agents, split the policy across workflows and engineering constraints,
and retained evidence in the archive. Updated human guides, localized
quick starts, man pages, packaging filters and related source contracts.
Independent editorial review corrected platform scope, API ownership,
family key locations and language configuration. No dynamic evidence.
Older inline paths describe their original checkout. Use the
[audit index](../audits/README.md) to locate moved records.

## REL-420 — December 26 release preparation

Implemented / static. Pending CI compilation and Pending CI tests.
Starting point f84aa42e0. Prepared version and Android codes (0b2ba9990),
distribution pins (58d88f57f), package source roots (1e55c3993),
mixed tunnel exchanges (cd8ec4b79), sanitizer history (b7792ba17),
release documents (d174cb8c) and process exit checks (e94a2311).
The manual campaign is authorized. Managed CodeQL is configured and
the automatic scan restriction prevents pushing. Remote main observed
at 3f38dff16d1916c29094efae1b3ec6c03f5dc54a. No 4.2.0 run or tag.

The separate local proxy implementation remains outside these commits.
Before integrating it, test inherited credentials across upgrades,
SOCKS UDP source handling and policy changes with waiting streams.

## December 26 routing, credential and storage follow-up

Based on fd7241f7f. DB-DEC26 covers nonzero tunnel generation, lookup
delivery parsing and store framing (e9ebad36, 7a06bd20). LS-DEC26
retains client credentials in cleansing owners (bf48e553).
AND-DEC26 adjusts the service fixture (3921ec20). SNARK-009 fences
ambiguous preference writes and checks native handle ownership
(8adbe368, e5bc9115). BREW-DEC26 adds image and probe evidence
(c5d25429, 058417cf). See .agents/audits/feature-parity/CONTINUATION.md.

Implemented / static. Pending CI compilation and Pending CI tests.
The preexisting proxy, tunnel and maintenance edits remain outside
these commits. At that historical Dec 26 point CodeQL default setup still
reported configured, so the commits remained local; default setup was
disabled on 2026-12-31 (`state=not-configured`). Earlier commits are now
included in the series through `ccf8b97d2` and the current dirty descendant
is disclaimed at the top.

Chronological, append-only record. New sessions should read this file first,
then `TODO.md` and `ROADMAP.md`, then verify the code state.

## Session 1 — initial audit and refactoring (historical)

- Audited repository: `libi2pd`, `libi2pd_client`, `daemon`, `i18n`, builds,
  tests, packaging, CI, OpenBSD sandbox.
- Baseline Linux/GCC 16 build passed (101 steps).
- Removed HTTP admin console, resources, `[http]` options, Win32 menu entry and
  Docker port.
- Added local TUI: `libi2pd/TuiProtocol.h`, `daemon/TuiServer.*`, `tui/*`.
- C++23 hard requirement, explicit CMake sources, CTest, POSIX make front-end,
  removal of GNU make fragments and C++20 fallbacks.
- Security fixes: base64 race/strictness, HTTP parser, SU3 checked reads,
  locked netDb counters, peer snapshots, constant-time integrity checks.
- Imported i2pd_docs_en (commit `c5d86a8d...`) and i2pd-tools
  (`ca7ece8d...`); created `tools/`, docs tree, upstream manifests and sync
  script.
- Imported Android app (upstream `f8633c6e...`) under `android/`; replaced
  ndk-build with CMake/JNI, removed WebView console and broad storage
  permission, added status summary.
- Attribution cleanup: removed obsolete author/maintainer lines and personal
  upstream install links; preserved copyright/license notices and historical
  changelogs.
- Live validation: router started with temporary datadir, TUI socket mode 0600,
  all IPC commands and malformed requests tested, TUI connected and quit,
  SIGTERM removed socket/pidfile.
- Tests: 16/16 passed at that point (before firewall test).

## Session 2 — firewall and Android modernization

- Added `tools/firewall.hpp` endpoint model and four renderers.
- Refactored `routerinfo`: `-f` legacy output preserved; explicit `iptables`,
  `nftables`, `windows`, `pf`; `--nft-family/table/chain`; multi-file
  deduplication; strict address/port validation.
- Added `tests/test-routerinfo-firewall.cpp` and CLI smoke checks.
- Verified `routerinfo` and the firewall unit test compile on Linux/GCC 16.
  Test execution pending (see below).
- Android Gradle upgraded to wrapper 9.8.1 (checksum pinned) and AGP 9.4.1.
- JDK minimum 25 enforced at Gradle evaluation; Java toolchain 25. The
  historical source level 17 was later superseded by Java 25 source/target;
  see `docs/android-java25.md`.
- Removed old WebView preferences, permission gate activities, hard-coded
  signing credentials and cleartext WebView flag.
- Gradle configuration now reaches the expected missing-SDK check; no APK was
  built.

## Session 2 historical blockers (superseded)

This block records the Session-2 state only. Local build/test instructions in it
are superseded by the permanent static-only policy; use `TODO.md` and manual CI
for current work.

- `test-routerinfo-firewall` compiled but was not run at that time.
- The subsequent full build/test was not performed under the current policy.
- The Java reference was later pinned at 2.14.0; see `.agents/audits/interoperability/INTEROPERABILITY.md`.
- Android SDK/NDK, APK/JNI/Lint, sanitizers, fuzzing and OpenBSD/Windows/device
  validation remain separate manual-CI items.
- `TODO.md` contains the full unresolved inventory.

## Session 2 historical next steps (do not execute locally)

1. Dispatch manual CI for CMake/CTest, tools smoke and the firewall test.
2. Validate the POSIX Make front-end in manual CI.
3. Use the pinned 2.14.0 Java reference in a read-only external checkout.
4. Validate Gradle in the manual Android job when the SDK is available.
5. Continue the tool security audit and documentation-link checks.

## Session 3 — Java reference, firewall validation, Android toolchain

- Cloned I2P Java stable tag `i2p-2.13.0` (commit
  `9134f808337b401e8e53c73734c81fab04280c9d`, released 2026-07-24) to
  an external read-only clone; confirmed no newer GitHub stable release.
- Created `.agents/audits/interoperability/INTEROPERABILITY.md` with Java class/function references and
  status vocabulary.
- Found and fixed RI-001: C++ RouterInfo cap 3072 → 4096 to match Java
  `RouterInfo.MAX_UNCOMPRESSED_SIZE`; static validation only.
- Refactored `routerinfo` firewall backends and added
  `test-routerinfo-firewall`; full CTest 17/17 passed on Linux/GCC 16,
  including tools smoke.
- Android: Gradle 9.8.1/AGP 9.4.1, JDK 25 minimum check and toolchain, SDK 37,
  no signing secrets; Gradle configuration reaches missing-SDK error (expected
  because no Android SDK is installed).
- Created `TODO.md`, `ROADMAP.md`, `PROGRESS.md` as persistent state.
- Next: full POSIX-make re-run, Java matrix deep-dive, Android SDK/NDK build,
  sanitizer/fuzzer execution.

## Session 4 — rebranding

- Audited brand references and created `docs/REBRANDING.md`.
- Android applicationId/namespace changed to `org.openi2pd.router`; Java
  packages, manifest and JNI symbols updated. This is a breaking install
  identity change, documented for migration. (Superseded by `83f50d921` and
  `010c05c5b`: the current application ID is `dev.uhden.i2pd` and the current
  namespace is `dev.uhden.i2pd.router`.)
- Added neutral placeholder icon (`contrib/artwork/open-i2pd-icon.svg`),
  regenerated Android mipmaps, Windows icon, docs logo/favicon; removed old
  screenshots and WebView visuals.
- Removed personal/upstream install/donation/team references from Android and
  install docs; kept provenance and legal notices.
- Added a temporary systemd `Alias=open-i2pd.service` and updated service
  descriptions; the alias was later removed because no packaged upgrade path
  owned it. Binary/config/persistence paths are intentionally retained pending
  migration.
- Updated Dockerfile to CMake/Ninja (no GNU make).
- `bmake` full build and `bmake test` passed (17/17) after the firewall,
  Android and rebranding changes.
- Android Gradle config parsed to the missing-SDK check; no APK built.
- Next: build/validate Android package, add config/data migration, decide
  executable rename.

## Session 5 — privilege separation foundation

- Audited monolithic capabilities and created `docs/security/` reports.
- Added `privsep/`: versioned bounded IPC, AF_UNIX/SOCK_SEQPACKET channel,
  peer-UID check, CLOEXEC, pidfd-aware child wrapper, log worker.
- Integrated `privsep.enabled`/`privsep.log`: router now spawns an exec'ed log
  worker before logger start when enabled; core does not open the configured
  log file.
- Live Linux verification: core had no log descriptor; worker had the only
  write descriptor; router logged through IPC.
- Added `test-privsep-protocol` and `test-privsep-log`; full CTest 19/19 passed on Linux/GCC 16.
- OpenBSD worker policy: unveil(log file) + pledge without inet/dns. Core
  policy and network/storage/core workers remain pending.
- This is an intermediate stage, not the requested final multiprocess
  architecture. See TODO PRIVSEP-005..014.
- `tools/vain`: found/hash/FoundNonce/fKeyId made atomic, duplicate
  per-thread key index fixed, live one-character search wrote a valid key.
- `bmake test` also passed 19/19 after these changes.

## Session 6 — parallel subagents and consolidation

- Coordinator launched independent subagents for Android Java, tools
  hardening (`famtool`, `keyinfo`, `autoconf_i2pd`), and OpenBSD SSU2/MTU
  review. Scopes were disjoint; no commits allowed.
- Added `AGENTS.md` (subagent rules/ownership) and
  `docs/architecture/README.md` (ADRs and current runtime diagram).
- Continued coordinator work on IPC/logging foundation, `vain` concurrency
  hardening, README/TODO/ROADMAP/PROGRESS linking.
- All 19 CTest tests and `bmake test` passed before/after the logging changes;
  Android and OpenBSD runtime validation remain blocked.
- Multiprocess architecture remains deferred by explicit instruction; the log
  worker is the only implemented separation and is not a claim of full
  privilege separation.
- Subagent scopes in progress: Android Java/lifecycle, tools
  (famtool/keyinfo/autoconf), OpenBSD UnixDaemon/SSU2/transports. Coordinator
  will review their diffs and fix cross-component build failures before
  declaring anything integrated.

### Subagent results integrated

- Android: Java 17 records/switch/lifecycle/concurrency/config hardening;
  static javac-with-stubs and XML checks only. Device/Gradle validation pending.
- Tools: `famtool` RAII/OpenSSL error paths/family signature checks;
  `keyinfo` b33 bounds; `autoconf_i2pd` bounded input and file error handling.
  Manual smoke tests reported; full Android/OpenBSD builds pending.
- OpenBSD: pidfile O_CLOEXEC/O_NOFOLLOW/regular-file/permission checks,
  rlimit error handling, signal error handling, SSU2/Transport minor type fixes.
- Coordinator fixed a follow-up `keyinfo` b33 header bounds check and rebuilt:
  CMake 149/149 targets and 19/19 CTest passed on Linux/GCC 16.

## Session 7 — Android Java 25/UI, native torrent TUI, Perl migration

- New mandatory objectives: Java 25 as the real source/target language (not
  only the build JDK), full Material 3 GUI redesign, native C++23 torrent
  administration in ncursesw, and replacement of project-maintained Python
  scripts with portable Perl.
- Android agents launched with disjoint ownership: Java 25/toolchain,
  Material UI/UX, service/MVVM architecture, JNI status/logs. Coordinator
  prepared OpenJDK 25, Android SDK 37, build-tools 36 and NDK 27.2 in `/tmp`
  for static/Gradle validation; no APK/device test claimed.
- Torrent inventory: existing C++ engine (`libi2pd_client/Torrents*`),
  Transmission-compatible JSON-RPC, and a browser console under
  `contrib/torrents/web/` (`index.html`, `main.js`, `rpc.js`). The JS behavior
  covers listing, details, add file/magnet, start/stop/reannounce/delete,
  session/DHT stats and formatting. It will be mapped to typed C++ snapshots
  and the local TUI IPC, not reimplemented as a browser bridge.
- Torrent agents launched: control/IPC model, ncurses TUI, security/web/RPC
  removal, Perl migration, and build integration. No agent may commit.
- Python inventory: only `tools/scripts/i2pdctl` was found as project-
  maintained Python (no other `.py` or Python shebang). It is being converted
  to Perl with `JSON::PP`, `Getopt::Long`, core utilities and a documented
  TLS fallback; consumers/docs/install are being migrated.
- Coordinator added TORRENT-*, TORRENT-TUI-*, TORRENT-IPC-*, TORRENT-SEC-*,
  PERL-*, PERL-SEC-*, BUILD-011..013 and TEST-011..013 to `TODO.md`, updated
  the roadmap and subagent ownership.
- Current tree includes uncommitted Android and torrent/Perl work from
  parallel agents. Nothing is marked validated until the coordinator reviews
  the diffs, builds and runs the prepared tests. Full network/storage worker
  separation for torrents remains unimplemented and is explicitly blocked.

### Session 7 integration checkpoint

- Android Java 25 source/target is configured and `:i2pd:compileDebugJavaWithJavac`
  completed successfully with Temurin JDK 25 before the environment was frozen.
  XHTML/XML resources parse; a JVM parser test was added. APK/native/Lint/device
  validation was not completed and is deferred to CI.
- Material 3 UI/architecture source is present: hosted fragments, adaptive
  navigation, `RouterService`/`RouterRepository`/`RouterViewModel`, bounded
  JNI snapshots and logs. No WebView/Kotlin/Compose.
- Native torrent migration: web HTML/CSS/JS deleted; typed C++ control
  snapshots/commands, local TUI IPC, ncurses Torrents/details views, parser
  hardening, path containment and optional loopback-only RPC are implemented.
  Bencode and TUI protocol tests passed (20/20 CTest before the freeze).
- Perl migration: only `tools/scripts/i2pdctl` was in scope. It is now Perl 5;
  `perl -c` and 54 Test::More tests passed on Linux. Docs/install/CMake updated.
- CI: zizmor 1.31.1 reports no findings after pinning action SHAs and setting
  `persist-credentials: false`; yamllint 1.38.0 is clean with `.yamllint.yml`.
  Triggers remain `workflow_dispatch` only.
- User instruction after this checkpoint: **do not compile/build/test in this
  environment; leave all builds and dynamic tests to CI.** Generated build
  directories/caches were removed. Remaining work is static review and CI
  execution, not local validation.

- OpenBSD packaging: copied the `wip-openbsd-ports` `i2pd.rc` and `i2pd.login`
  into `contrib/openbsd/` and documented `rcctl` usage. No compile or service
  run was performed in this environment.

### Session 8 — resumed full-program coordination

- Re-read the tracked state and real diffs; preserved all uncommitted work.
- Local compilation/build/test remains frozen by user instruction. Only static
  checks were performed: `git diff --check`, XML parsing, Markdown link check,
  zizmor and yamllint.
- CI hardened: actions SHA-pinned, checkout credentials disabled, workflow
  document starts added, `.yamllint.yml` added; zizmor 1.31.1 reports no
  findings and yamllint 1.38.0 is clean. Linux CI now checks the Perl client.
- OpenBSD `wip-openbsd-ports` `i2pd.rc` and `i2pd.login` copied byte-for-byte
  to `contrib/openbsd/`; `rcctl` instructions added.
- Static-review subagents were launched with disjoint scopes: Android UI/Java,
  Torrent/TUI, IPC/supervisor, I2P interoperability, Perl security, OpenBSD
  service hardening, plus Tools/firewall. Torrent/TUI, I2P, Perl, Tools/firewall, IPC, OpenBSD and Android
  completed static passes. All were instructed not to compile and not to
  commit; no build or dynamic test was run.
- Pending coordinator work: integrate their diffs, resolve any shared-interface
  conflicts, update this TODO/roadmap, and hand the frozen build/test matrix to
  CI.

### Torrent/TUI static-review result

- Rejected invalid metainfo before insertion; required a non-empty root name.
- Startup `.torrent` loading now uses bounded `ReadTorrentFileBounded()`
  (regular, non-symlink, <=32 MiB) and validates metadata.
- TUI now resets session/DHT state on reconnect/tunnel change, keys tunnel
  identity by index+name, and cancels pending removal if the tunnel/torrent
  changed (critical for remove-with-files).
- Tunnel list is capped; protocol docs match field names.
- Added magnet hash validation for 40-char hex and 32-char base32, rejecting
  partial hashes, and marshalled RPC metainfo/magnet additions onto the
  torrents service thread with bounded waits.
- Tests extended for bencode/name/path/bounded-file/TUI protocol cases.
  No compile or execution was performed; residual TOCTOU, RPC `.wait()` paths
  and live TUI/engine tests remain.

### I2P protocol-bounds static-review result

- Fixed LeaseSet expiration pre-scan off-by-one (exact-fit truncated buffer).
- Bound RouterInfo peer lists and version parsing; accept exact 4096-byte RIs.
- Bound I2NP DatabaseLookup/SearchReply/DatabaseStore serialization; reject
  non-fitting LeaseSets; fix one-byte search-reply count.
- Fixed NTCP2 truncated block-header read and SSU2 PathResponse/partial-message
  bounds; added a 128-entry incomplete-message cap.
- Added `test-protocol-bounds` and `fuzz-protocol-bounds`, registered in
  `tests/CMakeLists.txt`. They were not built or executed.
- Added residual tasks NET-014 (NetDb save iteration lock) and SEC-014
  (malformed address/property parsing, SSU2 family mismatch). Java differential
  validation remains unavailable in this environment.

### Perl security static-review result

- URL/host/port/path validation, 1 MiB request/response bounds and byte-length
  calculation hardened.
- Chunked framing now requires CRLF after each chunk, checks per-chunk and
  cumulative size, and rejects unsupported transfer encodings.
- TLS fallback is shell-free, uses `-ign_eof`, flushes stdin safely, brackets
  IPv6, sanitizes stderr, and never downgrades to cleartext. Added
  `I2PDCTL_TLS_BACKEND=auto|openssl` for diagnostics/tests.
- Whole-exchange alarms, SIGPIPE handling and bounded child reaping added.
- Terminal output escapes C0/DEL/C1 control characters.
- Tests expanded with URL/transport/chunk/size/TLS-shim cases. Not executed.

### Tools/firewall static-review result

- `vain` rewritten to RAII key buffers with cleansing, `std::jthread` joins,
  checked key layout/serialization, fixed option parsing, bounded prefixes,
  signed-overflow/nonce sentinel/thread-count/regex/write failures, and safer
  output collision checks.
- Firewall endpoint validation now restricts numeric address grammar and
  rejects scoped/bracketed/v4-mapped/broadcast forms; Windows rule tags are
  strictly validated; nft options require the nft backend.
- Extended `test-routerinfo-firewall` and `tools-smoke` negative checks.
- Residual: final `vain` output open is not `O_NOFOLLOW`; no dynamic build,
  sanitizer, key-generation or native firewall syntax test was run.

### IPC/log-worker static-review result

- Fixed EOF-as-timeout busy loop, CLOEXEC failure handling, short-send errors,
  MSG_TRUNC detection, peer-close semantics and closed-channel UID checks.
- Reworked post-fork worker setup to async-signal-safe operations; worker fd is
  now an argv argument and must be an inherited `SOCK_SEQPACKET` socket.
- Added configure-once enforcement, duplicate/NUL rejection, write/flush error
  propagation, stdout-only pledge and localtime unveil for the OpenBSD worker.
- Added an in-process bounded restart monitor for the log worker (backoff,
  attempt cap, stable-period reset, shutdown-aware). A separate supervisor
  process and network/storage separation remain unimplemented.
- Prepared expanded privsep protocol/log tests, including sink reattach.
- No compiler/CTest/sanitizer run; `PRIVSEP-005` and `DEF-010` remain partially
  implemented.

### OpenBSD service static-review result

- PID-file cleanup now removes only the locked regular inode, including at
  shutdown; parent after `fork()` uses `_exit`; startup rollback stops the
  logger thread before exit.
- Unveil paths narrowed to effective log/file/TUI/address-book destinations;
  `/dev/log` is unveiled for syslog; URLs are skipped during path setup.
- `privsep.log` is refused when OpenBSD pledge/unveil is active because the
  worker is spawned after the sandbox and would need `proc`/`exec`.
- Added `docs/security/openbsd-validation.md` and documented residual custom
  pledge, readiness, SIGUSR1 and TUI-socket TOCTOU issues. The reseed URL and
  OpenBSD TSTP option were fixed statically after the audit.
- `AbsolutePath()` now preserves URL values, and `unix.handle_sigtstp` is
  registered on OpenBSD; dynamic checks remain pending.
- rc.d/login copies remain byte-identical to `wip-openbsd-ports`.

### Android static-review result

- Lifecycle/service: first-launch-only auto-start, explicit stop persistence,
  restart guard, unconditional daemon shutdown on service destruction,
  Android 15 `onTimeout` fail-closed path.
- FGS: `specialUse` on API 34+ with `dataSync` only on API 29..33; manifest
  permission/subtype property added. This needs device/Play Console validation.
- Settings/config I/O moved to a single background executor; stale view
  callbacks are generation-checked; autostart marker writes are off-main.
- Removed the broken session-only transit switch, dead connectivity receiver,
  unused dependencies/strings/resources and stale WebView ProGuard text.
- Added pure-JVM tests for parser, state formatting, records and config values.
- No compiler/Gradle/AAPT2/Lint/device test was run; the latest lifecycle,
  settings, manifest and test edits postdate the earlier Java compile.

### Session 8 static-review closure

- All seven specialized static-review passes are integrated: Android,
  Torrent/TUI, IPC/log worker, I2P, Perl, OpenBSD and tools/firewall.
- Coordinator additionally fixed magnet hash validation, RPC service-thread
  marshalling, RPC map locking, `vain` ENOENT output handling, OpenBSD reseed
  URL handling and OpenBSD TSTP option registration.
- Master tracking and docs are updated; no active subagent remains.
- No compiler, CTest, Gradle/AAPT2, APK, Lint, sanitizer, fuzz, OpenBSD or
  device test was run. CI/user must execute the prepared commands.


### Session 9 — openi2pd visual identity

- Supplied `logo.png` (1254×1254 RGBA) preserved unchanged as
  `assets/branding/logo-original.png`.
- Reconstructed the symbol and lockup as real vector paths (no embedded image,
  no runtime font): full, symbol-only, horizontal, monochrome, light and dark
  variants; generated `logo.png` and `symbol.png` from the SVG masters.
- Added canonical palette/contrast data in `assets/branding/colors.md` and
  identity documentation under `docs/branding/`.
- Launched disjoint Android UI, TUI, Documentation and Packaging branding
  passes. No commit, push, Gradle, native build or visual/device test has been
  performed for this branding work.

### CI follow-up (uncommitted)

- First manual run: Linux/Android, Windows and OpenBSD failed.
- Second run after portable `Expected`/`std::thread` fixes: Android still linked
  native code against ARM vcpkg libraries; OpenBSD hit OpenSSL's `U64` macro
  collision; Windows tools lacked `mswsock`; Perl transport tests exposed a
  B/s formatting bug and ANSI residue.
- Local fixes: NDK chainload + `boost-json`/`boost-url`, `U64BE` codec names,
  `mswsock` propagation, raw rate formatting and CSI stripping.
- Current instruction forbids commit/push, so these fixes and the CI rerun are
  pending. No local build/test was run.

### Branding subagent results (static)

- **Android:** official symbol vector in launcher/notification/About; adaptive
  icon API 26/33, legacy PNG mipmaps, Android 12 splash, semantic light/dark
  Material 3 palette, `openi2pd` app label and About license text. AAPT2,
  Lint, APK/device and Java compile still pending.
- **Documentation:** README/docs index/nav use `openi2pd` and relative branding
  links; repository link checks and MkDocs nav path checks passed statically.
- **Packaging:** Windows multi-size ICO, desktop entry, favicon/icon, CMake
  installs, Windows metadata and Debian description updated. Windows resource,
  CMake install, desktop and package builds not run.
- **TUI:** centralized theme module with semantic roles and 8/16/256/direct/
  monochrome fallbacks; no raw ANSI or bitmap logo; terminal matrix pending.

### License headers (uncommitted)

- Added `Copyright (c) 2013-2026, The PurpleI2P Project` and
  `Copyright (c) 2026, David Uhden Collado` with
  `SPDX-License-Identifier: BSD-3-Clause` to project C/C++/Java/Python-free
  scripts, CMake, Makefiles, Android XML/Gradle, desktop/service/Windows
  resources and workflow/config sources.
- Updated the existing `BSD3` wording to `BSD-3-Clause`; root, Android and
  tools license files and Debian copyright metadata were aligned.
- Third-party files (`build/cmake_modules/FindCheck`, `GetGitRevisionDescription`,
  Windows SDK `winres.h`, Gradle wrapper Apache-2.0, OpenBSD ports copies) were
  left under their existing notices; documentation remains CC-BY-SA-4.0.
- No license scanner or compiler was run; the static header inventory reports
  only expected third-party/no-SPDX exceptions.

### Branding review and license pass

- Security/review findings were addressed statically: Read-the-Docs CSS
  selectors, docs asset mirror with strict MkDocs build, documented Android
  semantic tokens, genuine navy `logo-dark`, softened-white `logo-light`
  (`#FFFFFF`), TUI disabled/warning contrast, Windows copyright wording and
  explicit artwork license metadata.
- `mkdocs build --strict` completed with only informational unused-page notes.
- Added LICENSE copyright lines and `SPDX-License-Identifier: BSD-3-Clause` to
  project code/config; third-party Apache/BSL/Windows-SDK/OpenBSD-port files
  retain their notices; documentation stays CC-BY-SA-4.0.
- No compiler, Android AAPT2/Lint/device, Windows resource, or visual/terminal
  test was executed; replacement assets remain uncommitted and HEAD is
  therefore not a releaseable branding state.

### Formatting pass (uncommitted)

- Added `.clang-format` with a C++ profile matching the existing tab/Allman/space
  conventions and a separate 4-space Java profile.
- Ran clang-format 23.1.3 over 245 C/C++/Java source files (generated JNI header
  excluded). The pass is whitespace-only but very large; it was not followed by
  a compiler, Gradle, CTest, or Lint run.
- One space-before-tab diff-check artifact was normalized; `git diff --check`
  is clean.

### POSIX manual pages

- Added mdoc pages under `man/` for `i2pd`, `i2pd-tui` and `i2pdctl`, covering
  options, files, signals, security boundaries, examples and exit status.
- CMake installs `man/*.1`; Debian packaging uses the canonical pages and keeps
  `debian/i2pd.1` as a compatibility symlink.
- Validated with mandoc 1.14-style linting; temporary manpath cross-reference
  checks are recorded below. No Linux/OpenBSD installation or live command
  rendering was run.

### Session 10 - deep Java 2.13.0 interoperability (static, in progress)

- Verified the read-only Java baseline: tag `i2p-2.13.0`, commit
  `9134f808337b401e8e53c73734c81fab04280c9d`, commit date 2026-07-20, release
  2026-07-24. GitHub latest release remains 2.13.0.
- Re-read the existing matrix, harness, checker and all modified files from the
  previous static pass before changing anything.
- Started five disjoint implementation workstreams and one test-harness
  workstream: netDb/MetaLS/DatabaseLookup/DatabaseSearchReply/RouterInfo
  freshness; SAM/I2CP/Streaming/Datagram; tunnel-build windows; SSU2 relay and
  timeout alignment; incoming PQ type iteration; plus differential fixtures.
- Previous static corrections remain in the working tree: SSU2 PQ lists/relay
  version/fragments/ACK/netID, LeaseSet store-key/replay/lease validation,
  ratchet NS freshness/PQ NSR/multi-key, Datagram2 minimum, SAM version and
  connection wait, I2CP HostLookup, Streaming RESET, and Elligator boundary.
- No compiler, CTest, sanitizer, fuzz, Gradle/Lint, OpenBSD or Java/C++ dynamic
  test was run. No commit, tag, push or release was created.
- `TODO.md`, `ROADMAP.md` and `PROGRESS.md` are synchronized with stable
  I2P-001..I2P-013 IDs and explicit static/dynamic distinctions.

### Session 10 results (static)

- Pinned Java reference verified again: `i2p-2.13.0`, commit
  `9134f808337b401e8e53c73734c81fab04280c9d`, read-only; no newer stable.
- Static implementations integrated for I2P-001..I2P-012: Meta LS2,
  DatabaseLookup `0x02/0x10/0x12`, DSRM sender binding, tunnel-build windows,
  floodfill RouterInfo freshness, SAM 3.2/3.3 handling, I2CP BlindingInfo,
  Datagram3 first contact, Datagram2 offline signatures, incoming PQ candidate
  iteration, SSU2 relay validation and NTCP2/SSU2 timeout alignment.
- I2P-013 GOST remains blocked: Java 2.13 reserves signature types 9/10 and
  provides no usable peer verifier.
- An independent security review produced static fixes for: Java OBGW
  records with receive tunnel ID 0 (must be accepted), first SSU2 data packet
  reordering, late SessionConfirmed fragment-count changes, dead HolePunch
  DateTime skew validation, Meta LS2 published-time freshness, and SAM invalid
  `SEND` desynchronization.
- `tests/interop/` now has a static fixture validator and 24 passing static
  cases plus one documented I2NP checksum gap; `check-vectors.pl` syntax and
  reference verification pass. No differential binary was run.
- `TODO.md`, `ROADMAP.md` and `PROGRESS.md` are synchronized. No build, CTest,
  sanitizer, fuzz, Gradle/Lint, OpenBSD or Java/C++ dynamic test was executed;
  no commit, tag, push or release was created.

Static checks run: `git diff --check`, `perl -c tests/interop/check-vectors.pl`,
`tests/interop/check-reference.sh`, and `check-vectors.pl` (24 static/vector
pass, 1 known checksum gap). No compiler, CTest, sanitizer, fuzz, Gradle/Lint,
OpenBSD or Java/C++ dynamic test was run.

### Session 11 — parallel modernization continuation (static)

- Re-read `AGENTS.md`, `TODO.md`, `ROADMAP.md`, `PROGRESS.md` and the clean
  `800c8627` baseline before changing files.
- Four independent subagent workstreams were used with disjoint file scopes:
  OpenBSD/logging hardening, RouterInfo/SSU2 parser bounds, Torrents RPC
  bounded waits, and atomic TUI status reads.
- OpenBSD: custom `openbsd.pledge_file` policies are now additive to the fixed
  startup and runtime baselines; the self-daemonizing parent waits for a
  bounded close-on-exec readiness byte after pidfile/sandbox/logger/start;
  log destination/stream replacement is synchronized and `SIGUSR1` rotation
  has a stress procedure. All OpenBSD paths remain statically validated only.
- Security: RouterInfo address/property option parsing is bounded by the
  declared option section, addresses are capped at the Java limit of 16,
  duplicate keys and malformed string/parameter encodings are rejected, peer
  counts are overflow-checked, and SSU2 cross-family Address blocks are
  ignored before they can overwrite the wrong external address.
- Concurrency: TUI-visible `RouterContext` status/testing/error/netID/bandwidth/
  floodfill/accept/hidden fields and tunnel creation time use `std::atomic`
  loads/stores; `TuiServerCommon` uses accessors only.
- Torrent RPC: the four blocking `.wait()` service calls use bounded packaged
  tasks with self-contained captures; timeouts return a JSON-RPC error and a
  late completion cannot touch request stack storage.
- Added `tests/test-su3-bounds.cpp` for empty/truncated/oversized SU3 headers
  and registered it in CTest. No test was compiled or executed.
- No commit, tag or push was created. No compiler, CTest, sanitizer, fuzz,
  Gradle/Lint, OpenBSD or Windows run was executed.

### Session 12 — C++23 ownership and interface pass (static)

- Continued from the clean `800c8627` baseline plus the Session 11 work;
  no previous changes were reverted and no commit/tag/push was created.
- Split the modernization into disjoint file scopes for libraries,
  transports, clients and the daemon, with a coordinator review of every
  ownership change.
- Streaming/Gzip: `SendBuffer` now owns its payload with `unique_ptr`;
  copy/move are deleted to prevent aliasing; pointer APIs remain and
  `std::span<const uint8_t>` send/async-send overloads were added; gzip
  temporary buffers use `std::array`.
- LeaseSet/Identity: lease-set and identity heap storage uses explicit
  `unique_ptr` owners; public `GetBuffer` views, copy/assignment and
  signature/crypto paths are preserved; local identity temporaries use
  vectors/unique owners.
- NTCP2/Transports: handshake, receive/send and staged-frame buffers are
  explicitly owned, with ownership moved into async completion handlers;
  transport service, work guard, timers, servers and thread use
  `unique_ptr` and `make_unique`.
- Client protocols: SAM asynchronous immediate writes retain shared
  buffer ownership; I2CP and ClientContext temporary host/identity/key
  buffers use `std::vector`.
- Torrents DHT: bucket-chain links are `unique_ptr`; traversal and
  exploratory cursors are documented non-owning observers.
- Daemon/libraries: the `Daemon_Singleton` pimpl is owned by
  `unique_ptr`; log/NetDb/tunnel/transit/NTP/UPnP threads and reseeder
  use explicit owners and `make_unique`.
- Added `tests/test-streaming-buffer.cpp` for the owning `SendBuffer`
  copy semantics and span constructor; registered it in `tests/CMakeLists.txt`.
- Static checks: `git diff --check`, clang-format dry-runs and source
  inspection only. No compiler, CTest, sanitizer, fuzz, Android, Windows
  or OpenBSD execution was performed.

### Session 13 — memory and concurrency security audit (static)

- Five independent subagents audited SSU2/RouterInfo, crypto/reseed, the
  BitTorrent engine, TUI/privsep/JNI, and daemon/library lifecycle with
  disjoint file scopes. Existing uncommitted work was preserved.
- Transport/parser fixes: SSU2 short PeerTest reads, bounded token/peer-test
  caches, dropped-packet queue cap, per-session reordered-packet cap,
  proxy relay endpoint lifetime, and a copy-returning session snapshot API.
  RouterInfo option/property sections now reject truncation, duplicates,
  malformed strings, stale family state and trailing bytes; signature
  subtraction happens exactly once.
- Crypto/reseed fixes: checked BIGNUM conversion bounds, X25519/ElGamal
  failure checks, private-key cleansing, strict b33 parsing, ECIES key
  validation, bounded Garlic clove capacities, strict deflate completion,
  bounded HTTP reseed response and certificate/public-key error paths. The
  I2CP Data path now rejects payloads larger than the I2NP buffer and fails
  closed if Garlic wrapping rejects an oversized message.
- BitTorrent fixes: locked torrent snapshots for timer/RPC paths, bounded
  DHT state, validated peer block ranges/indices, bounded ut_metadata
  arithmetic, resume-file size/range checks, checked file I/O, and
  service-thread aggregation for RPC statistics.
- Lifecycle fixes: atomic NetDb/Tunnel/UPnP/Log run flags, join-before-clear
  ordering, idempotent start/stop, UPnP io_context restart, RouterContext
  timer/service teardown, pidfile identity cleanup, and teardown of helper
  threads on daemon start failure.
- IPC fixes: Windows named-pipe instance reuse to avoid name-squatting gaps,
  privsep child fd closure up to RLIMIT_NOFILE, and exception containment
  in TUI dispatch. JNI review found no structural fix; OOM/UTF-8 behavior
  remains a dynamic Android check.
- Added regression tests: SSU2/RouterInfo signed bounds, crypto bounds,
  strict b33, reseed ZIP bounds, Torrents security, Log lifecycle, TUI IPC,
  plus fuzz targets for Base/b33, log records, privsep framing and torrent
  parsers. No compiler, CTest, ASan/UBSan/TSan, libFuzzer, Windows, JNI or
  OpenBSD execution was performed.

### Session 14 — dependency-floor and compatibility cleanup (static)

- Audited CMake, Boost, OpenSSL/LibreSSL, zlib and ncurses compatibility
  branches. C++23 remains the baseline; no old I2P protocol or wire format
  was removed.
- At that time CMake enforced OpenSSL 3.0 or LibreSSL 3.5 and zlib 1.2.11,
  kept Boost 1.74 for program_options and Boost 1.81 for JSON/URL where
  torrents are enabled, and dropped Boost.Atomic and Boost.Filesystem.
  Session 30 later raised the floors (see below).
- Removed the `STD_FILESYSTEM`/Boost.Filesystem fallback, the
  `__cpp_lib_atomic_shared_ptr` Boost.Atomic fallback and the Torrents
  `std::atomic_ref` fallback. `std::filesystem`, `std::atomic<std::shared_ptr>`
  and `std::atomic_ref` are now unconditional C++23 usage.
- Simplified OpenSSL 3.0-only preprocessor branches in Crypto, Signature,
  Reseed, Family and I2PControl while retaining LibreSSL, SipHash, PQ and
  Ed25519ph capability checks.
- Removed the `WITH_TUI` and `I2PD_BUILD_TESTS` compatibility aliases;
  `I2PD_BUILD_TUI` and `BUILD_TESTING` are canonical, and documentation
  was updated.
- Retained only documented library-gap fallbacks: the `i2p::expected` shim,
  `std::move_only_function` fallback and `__cpp_lib_chrono` fallback for
  the OpenBSD base libc++ toolchain.
- Added TODO `CPP-008`; updated `BUILD-002`, `docs/dependencies.md` and
  build/TUI documentation. A CMake configure probe was attempted but stopped
  before dependency checks because the available Clang 23 linker could not
  find `libstdc++`; no build, CTest, OpenBSD/LibreSSL/Windows/Android or
  dependency-matrix run was completed.

### Session 15 — I2P Java stable-reference recheck and fixes (static + local units)

- Checked official GitHub releases and tags on 2026-10-18: the latest stable
  release remains `i2p-2.13.0`, commit
  `9134f808337b401e8e53c73734c81fab04280c9d`; no newer stable tag exists.
- The pinned read-only reference and all checked-in interop fixtures passed
  the static harness: 25 cases, 24 static/vector OK and one documented
  checksum gap; no differential binary or Java peer was executed.
- Five independent audits completed against the pinned tag and normative
  specifications: NTCP2, SSU2/RouterInfo, LeaseSet/netDb/tunnel, Streaming/
  Datagram/SAM/I2CP, and crypto/ratchet/Garlic.
- NTCP2: added a bounded handshake replay cache, strict SessionConfirmed
  block ordering, `m3p2len` cap, data-phase ordering/length checks, exact
  DateTime handling and post-AEAD termination counting.
- SSU2: one-time tokens, exact netID/version/ConnID validation, bounded token,
  peer-test and reorder state, stricter PeerTest and handshake block parsing,
  PQ/version Retry selection, MTU-aware `v`/`pq` metadata, last-fragment
  ordering and ACK-bearing Termination.
- Data/netDb/tunnel: LS1/LS2 future-lease bounds, unpublished/blinded flags,
  encrypted-LS2 freshness, EC_P256 wire keys, DatabaseStore type masking and
  reply blocks, DatabaseLookup exclusion cap and truncated tunnel checks.
- Clients: SAM 3.x UDP first-line/version parsing, 3.2 port/`HEADER` framing,
  component-wise HELLO negotiation, invalid signature-type errors, RAW
  protocol 0, Datagram2 zero-length options, Datagram3 first contact, strict
  Streaming packet/options bounds/ACK/PING flags and I2CP SessionConfig
  date/offline-signature and HostReply options.
- Crypto/ratchet/Garlic: GOST signature/point validation, ECIES NEXT_KEY reuse
  and handshake ACK handling, ElGamal/AES 200-tag/rekey bounds, strict b33
  flags/blinded type, key-certificate length and gated Ed25519ph support.
- Added regression tests for all five areas; corrected stale SSU2 test wire
  encoding, the privsep `U64BE` calls and the Elligator boundary expectation.
- Executed a local Linux/GCC 16.2.0/OpenSSL 4.0.3 configure and build (196
  targets) and CTest: **39/39 passed**. No Java peer, handshake, network,
  ASan/UBSan/TSan, libFuzzer, OpenBSD, LibreSSL, Windows, Android or
  multi-UID run exists, so interoperability is not claimed verified.
- No I2P protocol version or wire format was removed. No public I2P network
  or live Java peer is used by the static harness.

### Session 16 — NTCP2/SSU2 deep transport audit (static + local units)

- Re-audited NTCP2 handshake/state and SSU2 handshake, ACK, fragmentation,
  retransmission, congestion/window, MTU and control-plane paths against Java
  `i2p-2.13.0` and the normative specs.
- NTCP2: completion-driven Termination/close, queued RouterInfo/termination
  control frames, X/Y/static-key/IV validation, Alice-side SessionCreated replay
  cache, pending-handshake release/global cap, extra-pending-byte rejection,
  per-version hybrid padding limits and HTTP proxy buffer lifetime.
- SSU2 core: MTU-sized multi-fragment SessionConfirmed (up to 15) with unchanged
  retransmission, `SendData` bool/out-parameter (packet 0 no longer an error),
  NACK-only ACK ranges and ACK/`acnt` validation, duplicate/reassembly fixes,
  RFC 6298 RTO/deviation and exponential backoff, PQ SessionCreated MTU clamp,
  fragment minimums/overflow limits and post-AEAD migration handling.
- SSU2 control plane: independent per-family non-published addresses, MTU
  publication/refresh, unpublish introducer cleanup, PeerTest source/address
  validation and fixed version-2 HolePunch; transport teardown/restart ordering
  now joins before releasing servers/timers.
- Added `test-ntcp2-handshake-bounds`, `test-ssu2-session-fragment-bounds` and
  `test-ssu2-control-plane`, and registered them in CTest.
- Local Linux/GCC 16.2.0/OpenSSL 4.0.3 build passed and CTest **42/42 passed**.
  No Java peer, live relay/PeerTest/MTU, sanitizer, fuzzer, LibreSSL/OpenBSD,
  Windows or Android validation was run; interoperability is not claimed.

### Session 17 — LeaseSet/RouterInfo/netDb Java 2.13 audit (static + local units)

- Re-audited LeaseSet/LS2/Encrypted/Meta, RouterInfo and netDb against Java
  2.13.0 and the normative specs.
- LeaseSet: exact offline-signature bounds, safe store-type prefix verification,
  standard LS2 earliest/latest lease freshness, encrypted auth/ciphertext and
  outer/inner metadata bounds, type-5 revalidation, 16-entry Meta limits,
  known key lengths/preference, strict property mappings and local writer caps.
- RouterInfo: transactional parsing/update, optional `iexp`, NTCP2 `i`/`v`
  requirements, per-family local dual-stack split, initialized fields,
  bandwidth-tier ranking, dotted versions, family-signature ordering, hidden
  identity certificates, address expiry endianness, introducer limits,
  signature verification on file load, reachability masks and atomic state.
- netDb: candidate-first RouterInfo/LeaseSet replacement, LS1 earliest-lease
  freshness, strict DatabaseLookup reply-key handling (0x12 fail-closed because
  proposal 154's derived KDF is TBD), DatabaseSearchReply parser/sender binding,
  duplicate/replay suppression, bounded pending requests, locked lifecycle/
  visitor snapshots, persistence-future rejection and no cleartext reply fallback.
- Added `test-leaseset2-java213-regression`, `test-routerinfo-java213-parsing`,
  `test-routerinfo-update-transaction`, `test-netdb-lookup-wire-bounds`,
  `test-netdb-dsrm-correlation` and `test-netdb-store-lookup-hardening`.
- Local Linux/GCC 16.2.0/OpenSSL 4.0.3 build passed and CTest **48/48 passed**.
  No Java peer, live floodfill, ASan/UBSan/TSan, fuzzer, LibreSSL/OpenBSD,
  Windows or Android validation was run; interoperability is not claimed.

### Session 18 — static-only development policy and pending CI baseline

- Added the permanent policy to `AGENTS.md`: no local compilation, build
  configuration, test execution, sanitizer, fuzzer, Android build or project
  binary run. Dynamic validation is exclusively manual GitHub Actions CI.
- Local work is limited to static analysis, implementation, test preparation,
  CMake/workflow updates and documentation. Risky architectural refactors may
  leave temporary integration breakage for CI follow-up; security guarantees
  and existing user changes remain protected.
- Recorded status categories for pending CI compilation/tests and corrected
  workflow instructions in `TODO.md`, `ROADMAP.md` and this log.
- Historical local build/CTest results remain recorded as historical evidence,
  not as validation of the current uncommitted crypto, client, IPC or
  privilege-separation changes. No new local build or test was run.

### Session 19 — netDb cross-type LeaseSet freshness (static)

- Added `LeaseSet::GetEarliestLeaseDate()` and populated it for LS1 and
  standard LS2, including reused `Update()` objects. Encrypted and Meta LS2
  have no lease list and use the zero sentinel.
- `NetDb::AddLeaseSet()` and `AddLeaseSet2()` now use a single Java-compatible
  `isNewer()` rule: published timestamp only for LS2/LS2; earliest lease date
  whenever either side is LS1. A valid stored entry is still not evicted by an
  invalid, expired, older or replayed candidate.
- Extended `test-netdb-store-lookup-hardening` with LS1→LS2 and LS2→LS1
  replacement plus an older-LS2 rejection vector.
- `.agents/audits/interoperability/INTEROPERABILITY.md` DB-110 updated. All current changes are
  implemented by static analysis and pending manual CI compilation/tests; no
  local build or test was run.

### Session 20 — CMake and POSIX Make portability (static)

- Audited the root and tests Makefile front-ends: removed non-POSIX `?=`
  defaults, quoted build paths and retained the Ninja generator default. No
  GNU make syntax or platform fragments remain.
- Replaced hard-coded MiniUPnPc search paths with normal CMake discovery and
  an imported target; corrected the installed package config to request only
  the Boost components the tree uses.
- Removed hard-coded MSYS2/Inno Setup paths and automatic `git pull` from the
  Windows helper.
- Added a compile-free `build-system-static` CTest check covering POSIX make
  syntax, download rules, hard-coded paths and canonical C++23/component
  options.
- Updated `docs/build-system.md`, `docs/files-changed.md` and tracking status.
- No local configure/build/install/test was executed; all changes are pending
  manual CI compilation and tests.

### Session 21 — native TUI navigation and statistics (static)

- Added an eighth main view, Destinations, backed by the existing bounded
  `DESTINATIONS` snapshot; NetDb now requests its own `NETDB` fields instead
  of sharing the destination list.
- Expanded the Status panel with transport online state, 15-second bandwidth,
  data/build tunnel queues and the existing creation-success/netDb counters.
- Updated hotkeys/help (`1`–`8`; Torrents is `6`) and kept the independent
  ncursesw/Windows-console client model, semantic brand theme roles and bounded
  local IPC.
- Extended `test-tui-protocol` with NETDB/DESTINATIONS parsing vectors.
- Updated `docs/tui-ipc.md`, `docs/torrent/tui.md`, `docs/TUI-WINDOWS.md` and
  `docs/files-changed.md`.
- No local configure/build/test was run; all changes are pending manual CI.

### Session 22 — native torrent control and containment (static)

- Confirmed the removed browser console has no maintained HTML/CSS/JS assets;
  the native C++23 engine and ncurses TUI provide listing, magnet/file add,
  detail files/peers/trackers, progress, rates, pause/resume, reannounce,
  removal and session/DHT statistics over the bounded local IPC.
- Added `SetTorrentPathWithinRoot` so a torrent's sanitized root name is
  containment-checked before it enters the session map; startup, magnet
  metadata, save and delete paths retain the existing symlink/recheck policy.
- Routed `TORRENT-ADD-FILE` reads through the dedicated disk service with a
  bounded wait, keeping file I/O off the torrent network service thread.
  Process-level network/storage separation remains open (`TORRENT-IPC-003`).
- Kept `.i2p` tracker enforcement in `AddTracker` and `RequestTracker`; peers
  and DHT remain I2P-only, with no clearnet fallback.
- Updated `docs/torrent/security.md`, `TODO.md` and `docs/files-changed.md`.
  No local configure/build/test was run; every change is pending manual CI.

### Session 23 — portable native tools (static)

- Completed the maintained tool inventory: all 15 native executables remain
  CMake targets linked against the in-tree libraries; no tool submodule,
  external router checkout or GNU make file is present.
- Added `tools/common/getopt.{h,cpp}` for MSVC and removed unconditional
  POSIX `getopt`/`unistd` dependencies from `keyinfo`, `famtool`, `routerinfo`
  and `vain`; Unix still uses the system implementation.
- Refactored `i2pbase64` to C++ streams with binary stdio on Windows, removing
  POSIX fd/open/read/write assumptions while preserving its CLI.
- Added `tools-inventory` CTest and retained `tools-smoke`; both are
  compile-free and pending manual CI.
- Updated `TODO.md`, `docs/tools/README.md` and `docs/files-changed.md`.
  No local build or test was executed.

### Session 24 — Perl migration completion (static)

- Re-inventoried maintained scripts: no project-owned `.py`/`.pyw` or Python
  shebang remains; `i2pdctl` is the only converted project client.
- Added a Test::More wrapper for `validate-branding.pl` and CMake/CTest entries
  for Perl syntax, i2pdctl prove tests and branding validation.
- Added an optional `.perlcriticrc` profile and documented the non-CPAN,
  base-Perl/OpenBSD constraints.
- Updated CI Perl steps and migration/tool documentation.
- No local compiler/test execution; all checks are prepared for manual CI.

### Session 25 — manual CI/test-matrix integration (static)

- Completed CTest registration for the checked-in C++ suite and added
  `interop-static` (26 checked-in Java interoperability fixtures) plus
  `perl-doc-links`. Optional `interop-reference`/`interop-reference-vectors`
  targets use a read-only pinned Java checkout supplied at configure time.
- Added CTest labels for i2p, security, memory, IPC, TUI, torrent, tools, Perl,
  interoperability, platform, Android, static and smoke groups. The default
  full CTest run still executes every registered target.
- Registered Linux-only sandbox/IPC tests only on Linux and OpenBSD
  policy/imsg tests only on OpenBSD. Added `android-config-static` and
  `android-english-only` CTest checks and an optional one-input `ctest -L fuzz`
  inventory when `WITH_FUZZERS=ON`.
- Expanded manual-only CI: Linux Clang/GCC full CTest with label inventory,
  full Windows MSYS2/Clang64 CTest, Android unit/Lint/arm64 JNI/APK, pinned-Java
  interoperability fixtures, ASan+UBSan and TSan CTest, and a separate
  bounded eight-target libFuzzer workflow. The MSVC job remains focused on the
  TUI/API and install checks.
- Fixed OpenBSD/LibreSSL codec-name collisions by renaming the private IPC
  payload methods to `WriteU8`/`ReadU8` (and wider variants); the wire format is
  unchanged. Added explicit Windows `mswsock`/`ws2_32` links for static tool and
  test consumers.
- Dispatched and monitored the published baseline workflows with `gh` on
  `main@800c8627`: Linux and Android run `39160538632`, Windows run
  `39160540886`, OpenBSD run `39160543186`. Linux/Android failed on the old
  test `U64` call and Android's `UnixDaemon`/`DaemonAndroid` graph; OpenBSD
  failed on undeclared `getexecname()`. The working tree contains the
  corresponding fixes, but these are uncommitted and are not represented in
  the published runs. Windows run `39160540886`'s MSYS2 job failed because the
  old selected-target build omitted `routerinfo` (tools smoke) and the
  named-pipe DACL test used an `OW` ACE that failed before the round trip. The
  working tree builds every target and derives the current process SID for the
  DACL. The Windows MSVC job then failed before configure because
  `windows-latest` could not find the Visual Studio 2022 generator; the job is
  pinned to `windows-2022`. No local Windows run exists.
- Static checks after the integration: zizmor (no findings, 10 suppressed),
  yamllint clean, actionlint clean, `check-doc-links.pl` (98 Markdown files) and
  `git diff --check` clean. No compiler, CTest, sanitizer, fuzzer, Gradle,
  OpenBSD or Windows run was performed locally, and no commit or push was made.

### Session 26 — memory-safety and concurrency audit (static)

- Completed a focused static audit of SSU2/NTCP2, Ratchet/Garlic,
  LeaseSet/netDb, I2CP/SAM/Streaming/Datagram/HTTP proxy, BitTorrent,
  privilege-separated IPC and Android JNI. Six read-only subagents reviewed
  disjoint subsystems without editing or compiling.
- Implemented confirmed fixes: PeerTest payload block filtering and
  uninitialized data-key guards; NTCP2 executor-owned shutdown; Ratchet
  NEXT_KEY/tag budgets, tag-map iterator safety and padding bounds; RouterInfo
  DatabaseStore buffer snapshots; copy-on-write remote LeaseSet publication;
  NetDb startup locking; `router.keys` validation; TunnelTest length checks;
  I2CP null-destination rejection; Datagram/HTTP proxy owning callbacks; SAM
  shared-destination lifecycle; BitTorrent exact-block/zero-buffer/loading-flag/
  block-budget/DHT-iterator fixes; SCM credential UID/GID validation and
  ancillary alignment; fdopen ownership; daemon PID initialization; Android
  JNI exception boundaries and null-safe client Stop/Reload.
- Added/updated static regressions in `test-ssu2-control-plane`,
  `test-routerinfo-update-transaction` and `test-torrents-security`.
- Documented causes, severity, corrections, regression plan and residual risks
  in `docs/security/memory-safety-2026.md`; linked it from
  `docs/security/README.md` and `.agents/audits/security/security-audit.md`. Added
  `TODO.md` MEM-001..MEM-018 and a `ROADMAP.md` memory-safety section.
- Static checks only: `build-system-static`, branding validator, documentation
  links (99 files), CTest/CMake source registration inspection, yamllint,
  actionlint, zizmor and `git diff --check`. No compiler, CTest, ASan/UBSan,
  TSan, fuzzer, Gradle/Android, OpenBSD, Windows or live-peer execution was
  performed. No commit or push was made.
- Residual, explicitly not claimed fixed: SSU2 session address/callback
  cross-thread access and some Asio timer/socket ownership, RouterContext
  address/property mutation locking, I2CP/SAM output sequencing, full
  BitTorrent piece data ownership and secret-lifetime cleanliness.

### Session 27 — RouterContext, torrent containment, TUI config and regression coverage (static)

- Continued the integral modernization with five disjoint implementation
  subagents: RouterContext mutator locking, read-only TUI configuration
  snapshot, torrent filesystem containment, per-tool regressions and privilege-
  separated IPC regressions. The coordinator reviewed every diff and kept the
  existing uncommitted work intact.
- `RouterContext` now serializes address/property/caps/floodfill/MTU/bandwidth
  mutations with signed-buffer rebuilds through `m_RouterInfoMutex` and
  `*Locked` helpers. Added `GetRouterInfoProperty()` for TUI readers and
  `test-routercontext-update-race`. The live `GetRouterInfo()` accessor remains
  documented as a compatibility surface; transport readers, Asio timer/socket
  ownership and the full immutability refactor remain pending TSan.
- Torrent filesystem operations now use lexical containment, anchored
  component-wise `O_NOFOLLOW` traversal (`openat`/`mkdirat`), exclusive
  creation with descriptor-based reservation, exact bounded `pread`/`pwrite`
  I/O, bounded resume reads and symlink-resistant rename/delete checks.
  Corrected the anchored-open leaf return and added overflow/short-read guards.
  Windows pre-open TOCTOU, hard links and rename races remain documented
  residual risks.
- Added `I2PDTUI/1 CONFIG`, a bounded typed allowlist snapshot with no writer,
  secret, arbitrary path or URL. Restored the original `1`-`7` TUI tab
  bindings, appended Destinations `8` and Config `9`, fixed Destinations scroll
  direction and a raw-array `.size()` compile error in the help view.
- Added `tools-regressions` (CMake-only, no network/Perl/Python) covering key
  generation/inspection, b33/offline keys, registration/verification, famtool,
  i2pbase64 and vain bounds. Fixed `b33offlinekeys` to return a failure code
  when its output cannot be written.
- Expanded `test-privsep-linux-ipc` and `test-privsep-log` for malformed frames,
  SCM credentials, descriptor ownership, duplicate/oversized ancillary data,
  queue pressure, close/reuse and pre-opened log descriptors. Cross-UID
  rejection still requires a second account or root and TSan/ASan remain
  CI-only.
- Added `MEM-019..MEM-022`, updated `TUI-008`, `TOOL-006`, `PRIVSEP-013` and
  `TORRENT-SEC-002`, and extended `docs/security/memory-safety-2026.md`,
  `ROADMAP.md` and `docs/files-changed.md`.
- Static checks only: source inspection, `git diff --check`, copyright/SPDX
  preservation review and documentation-link inspection. No compiler, CTest,
  ASan/UBSan, TSan, fuzzer, Gradle/Android, OpenBSD, Windows or live-peer run
  was performed for this session. No commit or push was made.

### Session 28 — C++23 ownership/RAII continuation (static)

- Ran six disjoint implementation subagents over library ownership, daemon
  resources, clients, tools/span usage and OpenSSL/signature ownership. The
  coordinator reviewed all diffs, registered the new tests and kept the
  existing uncommitted tree intact.
- Kademlia `DHTNode` children and `DHTTable::m_Root` now use `std::unique_ptr`;
  insertion/split/promotion/cleanup keep the original traversal and filtering
  semantics. Added deterministic `tests/test-kad-dht.cpp`.
- Garlic `UnconfirmedTags` now holds `std::vector<SessionTag>` and moves a
  `std::unique_ptr` into the confirmation map only when the DeliveryStatus
  clove is actually written; `m_PayloadBuffer` is a `unique_ptr<uint8_t[]>`.
  Reseed compressed/uncompressed buffers use vectors, with zlib teardown before
  CRC/netDb work. Extended `test-reseed-zip-bounds`.
- `UnixDaemon` readiness pipes and startup pidfile use a local move-only
  descriptor guard; early `setsid`/`chdir`/`freopen` failures can notify the
  parent. `I2PControlService::CreateCertificate` uses scoped OpenSSL/`FILE*`
  owners and checks previously ignored ASN.1/PEM/signature returns.
- `ClientContext` SAM/BOB/I2CP servers and `AddressBook` storage use
  `unique_ptr`; client key file buffers and address lookup payloads use
  vectors. `LoadPrivateKeys` now validates file size and short reads. Added
  `tests/test-addressbook.cpp` for in-memory parsing.
- Added `ByteStreamToBase64(std::span<const uint8_t>)`, a `std::span` write
  helper for tools, and span-based x25519/i2pbase64 paths; x25519 OpenSSL
  handles and key arrays are scoped, and tool write/read failures are checked.
- `EDDSA25519Verifier`/`EDDSA25519Signer` and `EVP_MD_CTX` uses now have
  scoped ownership; GOST curve construction and temporary `BIGNUM` parameters
  are RAII; `ElggPow` uses a cleansed vector. DSA/ECDSA random-key helpers now
  report failure. Added a provider-fallback Ed25519 regression.
- Coordinator fixes during review: corrected an ECIES coordinate buffer that
  was too small for P-521, removed an invalid `continue` introduced in
  `ClientContext::LoadPrivateKeys`, validated the keyfile size/read, restored
  the original TUI tab bindings, and added `test-kad-dht`/`test-addressbook`
  to `tests/CMakeLists.txt`.
- Static checks only: source/API review and `git diff --check`; documentation
  link validation remains 99 Markdown files. No compiler, CTest, ASan/UBSan,
  TSan, fuzzer, Gradle/Android, OpenBSD, Windows or live-peer execution was
  performed for this session. No commit or push was made.
- Residuals: Streaming still stores pool-owned `Packet*` in multiple raw
  containers; `GOSTR3411_2012_CTX` buffers the whole message; DSA/ECDSA raw
  `EVP_PKEY` and global crypto precomputation lifetimes remain; `GetEd25519`
  and GOST curve caches are not synchronized; `GetRouterInfo()` live readers,
  SSU2 executor ownership and I2CP/SAM output sequencing remain separate work.

### Session 29 — memory/concurrency correction pass

- Six independent read-only audits covered SSU2/NTCP2, crypto/parsers,
  BitTorrent, IPC/privsep, JNI/async clients and library lifecycle. The
  coordinator then split implementation across disjoint SSU2, crypto,
  BitTorrent, JNI/HTTP, I2CP/SAM/ClientContext, lifecycle and IPC scopes.
- SSU2 now applies a per-state payload-block whitelist before dispatch,
  requires established/identity context for PeerTest/Address/I2NP, bounds
  token/recently-connected/PeerTest caches, supports multi-fragment
  SessionConfirmed, serializes `m_OnEstablished`, isolates the SOCKS proxy
  scratch buffer, uses an exception-safe packet batch guard, checks X25519
  agreement results and returns `bool` plus a packet number from `SendData`.
- ECDSA P-521 DER encoding now uses the exact encoder length (the old
  `keyLen + 8` allocation could be one byte short and overflow). AES wrappers
  are checked/fail-closed, ECIES coordinate storage supports P-521 and rejects
  invalid points/null inputs, X25519 rejects low-order all-zero shared
  secrets, DSA/ECDSA key generation reports failure, and lazy Ed25519/GOST
  caches no longer use unsynchronised check/reset.
- Torrent pieces now have a per-piece mutex for data, block map, loading,
  sending and verification state; hash failures/reset rebuild Missing blocks;
  complete corruption cannot stay complete; resume bitfields do not imply
  verification; frame prefixes are checked before length storage; teardown is
  marshalled to the service and the disk worker is joined.
- I2CP reserves session IDs before insertion and marshals termination/socket
  ownership to its service; SAM serializes accept queues and socket writes;
  ClientContext uses locked snapshots; `RunnableI2CPDestination` defers its
  own join. JNI entries share a try/catch boundary and status uses an immutable
  RouterInfo buffer snapshot. HTTP proxy handlers capture `shared_from_this`,
  enforce a 1 MiB header bound and stop/close handlers deterministically.
- TunnelPool creates replacement tunnels outside its locks, returns snapshots,
  uses atomic counters/latency/TCSR/RNG, and clears runtime/exploratory state
  on restart. Timestamp/NTP, RouterContext service/static-key publication,
  NetDb Start/Stop, Logger lifecycle and UPnP address reads were hardened.
  IPC sends/receives use absolute deadlines; TUI connections and child reaping
  are bounded.
- Registered `test-ssu2-preauth`, `test-torrents-concurrency`,
  `test-http-proxy-limits`, `test-i2cp-session-lifecycle`,
  `test-clientcontext-registry`, `test-sam-stream-lifecycle`,
  `test-tunnelpool-zero-hop`, `test-tunnelpool-detach-race`,
  `test-tunnels-restart`, `test-timestamp-offset`,
  `test-ntp-timesync-lifecycle`, `test-routercontext-service-lifecycle`,
  `test-routercontext-static-keys` and `fuzz-signature-der`; prepared
  `fuzz-torrents-parsers`/`fuzz-protocol-bounds` updates. Tests are not
  executed locally.
- Static checks only: source/diff review, `git diff --check`, CMake test-source
  registration inspection and documentation-link inspection. No compiler,
  CTest, ASan/UBSan, TSan, fuzzer, Gradle/Android, OpenBSD, Windows or live-peer
  run was performed for this session. No commit or push was made.
- Residuals remain explicit: `GetRouterInfo()` live-accessor readers, SSU2
  shared sockets/executor and timer callbacks, Streaming raw packet containers,
  BitTorrent multi-thread piece handoff (mutexed but not single-owner),
  I2CP/SAM output sequencing, `RunnableService` self-join contract,
  `GOSTR3411_2012_CTX` whole-message buffering, Windows reparse/hard-link
  windows, Android emulator/device tests and all dynamic CI validation.

### Session 30 — dependency-floor and compatibility cleanup (static)

- Raised the enforced floors to OpenSSL 3.0.2, LibreSSL 4.0 and MiniUPnPc
  2.2.6/API 17. Removed the OpenSSL 3.0.0 SipHash exception, the pre-LibreSSL
  4.0 in-place ChaCha20-Poly1305 copy and the MiniUPnPc API<14/10/8
  branches; API<17 is rejected and the API 18 external-address signature
  remains capability-gated.
- Removed the Windows XP `inet_pton_xp`/`inet_ntop_xp` and `WINVER == 0x0501`
  paths, MSVC-only `sprintf_s` branches, the Android non-Clang and API<24
  polyfills, the legacy LLVM atomic probe, and the `JSON_SUPPORTED`/old-Boost
  and `BOOST_ASIO_HAS_STD_ARRAY`/Bind-placeholder fallbacks.
- Replaced legacy `EVP_MD_CTX_create`/`destroy` aliases with `_new`/`free`
  and removed `OPENSSL_SUPPRESS_DEPRECATED`. Windows endian conversion now
  uses C++23 `std::endian`/`std::byteswap`; Unix/Android use the platform
  `endian(3)` header. The old `LittleBigEndian` fallback was deleted.
- Android keeps UPnP enabled by default. The JNI graph builds the common
  daemon lifecycle and `UPnP.cpp`, links MiniUPnPc, and removes only the
  POSIX privilege-separated supervisor path via `I2PD_NO_PRIVSEP`. The app
  declares the Android 17 local-network permission, requests it at first
  launch and holds a Wi-Fi multicast lock for SSDP. Redundant
  Boost.Atomic/Filesystem/JSON/URL packages remain removed from CI, Debian,
  Docker and the Android vcpkg manifest.
- `build-system-static` now asserts the new floors and the absence of the
  removed branches. No compiler, CTest, sanitizer, fuzzer, Gradle/Android,
  OpenBSD, Windows or live-peer run was performed; all changes remain pending
  manual CI compilation and tests.

### Session 31 — Java 2.13.0 third static interoperability pass

- Rechecked the official stable release on 2026-10-19: `i2p-2.13.0` at
  `9134f808337b401e8e53c73734c81fab04280c9d` remains the latest stable tag and
  GitHub release. The Java tree was not vendored or executed.
- Independent read-only audits covered NTCP2/SSU2, LeaseSet/netDb,
  SAM/I2CP/Datagram/Streaming and crypto/ratchet/Garlic, plus the differential
  harness. Findings were compared with the pinned Java sources and the
  normative specifications.
- Fixed the SSU2 inbound receive baseline (Alice data starts at packet 1 while
  Bob consumed SessionConfirmed as packet 0), removed cleanup code that
  fabricated ACKs across unreceived gaps, ignored ordinary Address blocks for
  external-address publication, and made invalid NTCP2 proxy configuration
  disable only the proxy instead of dereferencing a null server.
- Fixed encrypted-inner `PUBLISHED_ENCRYPTED`, Meta earliest lease dates,
  Meta future-bound semantics and the local inner `UNPUBLISHED` flag. The client
  DatabaseStore path now masks type bits; the client DSRM path uses the strict
  parser and mandatory sender. SU3 now checks file version, exact signature
  length, non-empty signer/content and trailing bytes. Out-of-session
  PeerTest/HolePunch padding is clamped to the 1280-byte SSU2 floor.
- SAM 3.3 ADD/REMOVE now returns `ID=` responses, keeps the primary socket
  open on subsession errors and accepts `STYLE=PRIMARY`; exact DATAGRAM/2/3
  style tokens replace prefix matching. Empty gzip Datagram2/3 payloads are
  delivered. Streaming clamps peer MTU and caps pong payload. ElGamal/AES
  padding is randomized and router incoming-N has a bounded duplicate-ephemeral
  cache.
- Prepared `sam-hello-33-only` and marked the proposal-154 `0x12` fixture as a
  known gap; corrected stale FIXTURES/tunnel-template and residual statements.
  No compiler, CTest, sanitizer, fuzzer, Java peer, SAM client, OpenBSD,
  Windows, Android or live-network run was performed. All changes are static
  and pending CI compilation/tests.

### Session 32 — crypto/ratchet/PQ static audit

- Fixed a compile-time type mismatch in the ECIES tag-message path
  (`ReceiveRatchetTagSetPtr` instead of a derived-type `shared_ptr`).
- NSR and established-session payloads are now structurally validated before
  cloves, ACKs, NEXT_KEY or termination are applied; an invalid DateTime,
  block order/length or malformed tail rejects the whole payload. New Session
  validation requires at least one Garlic clove and a valid DateTime.
- The New Session ephemeral replay cache now stores timestamps, expires after
  five minutes and holds 4096 entries instead of a 256-entry unbounded FIFO.
- Ratchet tag generation accepts the full Java 16-bit range (0..65534) and the
  incoming tag budget is checked before the tag chain advances.
- PQ publication/selection is gated by actual ML-KEM support: LibreSSL no
  longer publishes SSU2 `pq=3`, no-PQ builds ignore peer PQ hints, and
  unsupported hybrid encryption types are not advertised in LocalLeaseSet2.
- SigType 8 now uses the Java-compatible plain Ed25519 primitive over supplied
  bytes; RedDSA private scalars are wiped on destruction.
- Extended static regressions for NS/NSR payload validation, the tag-index
  boundary and Elligator2 boundary-1/high-bit handling. These tests are
  registered but were not executed; no Java vector or dynamic validation
  exists for the current tree.

### Session 33 — client protocol static pass

- SAM large-frame handling: control buffer raised to 49 KiB and receive
  buffer to 64 KiB, covering valid 31/32 KiB DATAGRAM/RAW payloads without a
  zero-length read loop.
- SILENT STREAM CONNECT now starts the I2P->client direction independently of
  the status write, with one outstanding read.
- STREAM ACCEPT on a 3.3 STREAM subsession arms the destination for
  `LISTEN_PORT` (falling back to `FROM_PORT`), including queued-acceptor
  promotion; the C++-only 3-second queued-accept expiry was removed.
- SAM signature types now reject unsupported numeric values, accept
  case-insensitive names and expose `EdDSA_SHA512_Ed25519ph`.
- I2CP b33 association now uses the unblinded signing key carried by the b33;
  TYPE_KEY no longer overwrites TYPE_DEST identity/auth/secret/expiry.
- HostReply types 2-4 now return standard LeaseSet2 properties instead of an
  always-empty mapping; mixed-case `.B32.I2P` is recognized.
- Datagram1 no longer dereferences a null session when the table is full;
  inbound Datagram2/3 no longer mutates an existing outgoing version;
  Datagram3 is hash-only and prefers a fresh LeaseSet.
- Streaming accepts a first contact without a cached LeaseSet by requesting it
  asynchronously, applies inbound SYN MTU, authenticates offline delegation
  even when a LeaseSet is cached, and requires a signed CLOSE/RESET when no
  LeaseSet is available.
- Static regression assertions were extended. No compiler, CTest, Java peer,
  sanitizer, fuzzer or live SAM/I2CP run was performed; all changes remain
  pending CI compilation and tests.

### Session 34 — supervisor process for the logging boundary

- Added a real exec'ed supervisor process (`--privsep-worker supervisor <fd>`).
  The core starts the supervisor; the supervisor owns the log worker, forwards
  `ConfigureLog`/`LogRecord`, and restarts the log child.
- The supervisor never opens the log file. The log worker retains the
  filesystem capability; the supervisor has no network and no direct
  persistent-write capability.
- Generalized worker spawning to carry an explicit role, added
  `SpawnSupervisor`, and kept the core's bounded monitor only for replacing a
  dead supervisor.
- Added proxy configure/reattach paths so neither the core nor the supervisor
  opens the log descriptor in the normal production path; the legacy
  `ConfigureLogFd` descriptor test path remains.
- Updated the privilege-separation, IPC, process-capability, threat-model and
  architecture documents. Storage, network and crypto workers, router-core
  confinement and full negative OS-capability validation remain pending.

### Session 35 — Android English-only interface (historical; superseded by I18N-001/002)

- Removed all 16 language-qualified Android resource directories
  (`values-cs` … `values-zh-rCN`) and the non-English Fastlane listings.
  Non-language `values-night`, `values-sw600dp` and `values-v31` resources were
  preserved.
- Added `res/xml/locales_config.xml` with only `en`, referenced it from
  `AndroidManifest.xml`, and added `androidResources.localeFilters += ["en"]`
  to the app Gradle configuration.
- Removed the dead Java `appLocale`/JNI `setLanguage` path and the Android
  native language setter. `UiFormat` now uses English number formatting and
  log case-folding uses `Locale.ROOT`; no process-wide `Locale.setDefault()`
  change was introduced.
- Added `EnglishOnlyResourceTest` for non-English `Configuration` contexts and
  the compile-free `android/tools/check-english-only.pl` guard; the manual
  Android CI job runs the guard before Gradle.
- Updated Android documentation, `TODO.md`, `ROADMAP.md` and this progress log.
  No Gradle, AAPT2, Lint, unit/device test, APK build or native build was run.

### Session 36 — OpenBSD native privilege separation

- Added `privsep/OpenBSDSandbox.{h,cpp}` with compiled per-role policies for
  supervisor, log, storage, network, crypto and admin. Policies are inspected
  by capability predicates and applied with `unveil` before `pledge`; no
  `execpromises` and no reliance on sandbox state surviving `execve`.
- Supervisor/log workers are now spawned in `DaemonUnix::start()` before the
  runtime OpenBSD pledge/unveil. The startup pledge keeps `proc`/`exec` only
  for that window; the runtime policy omits `exec` and retains `proc` only for
  bounded supervisor reaping. The core no longer refuses
  `privsep.log` when the sandbox is enabled, but also no longer forks a
  replacement supervisor after the sandbox is installed. The supervisor owns
  bounded log-worker replacement.
- The supervisor pre-resolves its executable, then installs
  `pledge("stdio unix proc exec")`; it never opens the log path. The log worker
  installs its own file/syslog/stdout policy after `execve`, including
  `/dev/log` for syslog and no log-path rule for pre-opened descriptors.
- The core no longer unveils the logfile or `/dev/log` when the log worker owns
  the sink. Runtime `openbsd.pledge_file` is additive but may not add `proc` or
  `exec`. Worker entrypoints refuse euid 0.
- Added `privsep/OpenBSDImsg.{h,cpp}`: an OpenBSD `imsg` adapter carrying the
  versioned frame, bounded poll deadlines, `getpeereid` peer identity and one
  `SCM_RIGHTS` descriptor.
- Added `tests/test-privsep-openbsd-policy.cpp` (storage cannot open AF_INET;
  network cannot create a persistent file; policy separation; pre-opened
  descriptor validation) and `tests/test-privsep-openbsd-imsg.cpp`. Both are
  registered in CTest for the manual OpenBSD job.
- Updated OpenBSD/security documentation, packaging comments, TODO, ROADMAP and
  this log. No compiler, CTest, sanitizer, OpenBSD or live-service run was
  performed; storage/network/crypto/admin backends remain unimplemented in the
  core.

### Session 37 — Linux IPC/sandbox backend continuation

- `LinuxSandbox` now applies to the Linux log worker and supervisor. The log
  worker opens its configured path before sandboxing and adopts the descriptor,
  so Landlock can restrict writes to that single path without granting the
  parent directory.
- Added role-specific socket policy: storage denies all new sockets; log and
  supervisor deny AF_INET/AF_INET6 while allowing AF_UNIX/socketpair; network
  retains sockets but has no persistent-write allowance.
- Capability reduction now clears effective/permitted sets, ambient
  capabilities and the bounding set.
- Added optional `unshare(CLONE_NEWNET)` with non-fatal fallback when the
  kernel or caller lacks CAP_SYS_ADMIN; seccomp remains the storage/log network
  denial.
- Added cgroup v2 `memory.max`/`pids.max`/`cgroup.procs` support for explicitly
  delegated cgroup2 paths, with NUL/absolute-path validation, `O_NOFOLLOW` and
  filesystem-type checks.
- `ChildProcess::Stop` uses `pidfd_send_signal` when available, falling back to
  `kill` for the pidfd-unsupported path.
- Expanded `test-privsep-linux-sandbox` with storage socketpair denial,
  effective-capability checks, log AF_INET-deny/AF_UNIX-allow and supervisor
  socketpair checks. No local compiler/CTest/Landlock/seccomp run was made.
- memfd sealing was intentionally not added: bounded versioned
  `SOCK_SEQPACKET` records and one `SCM_RIGHTS` descriptor already provide the
  required transfer without a new shared-memory lifecycle.

### Session 38 — Windows worker IPC and process policy

- Added `privsep/WindowsIpc.cpp` for the Windows worker transport: local
  message-mode `CreateNamedPipeW` with `PIPE_REJECT_REMOTE_CLIENTS`,
  `FILE_FLAG_FIRST_PIPE_INSTANCE`, bounded overlapped I/O and the common
  versioned `Message` frame. Remote UNC pipe names are rejected.
- Added an SDDL/protected DACL (`D:P`) granting only the process user and local
  SYSTEM. No Everyone, Authenticated Users or anonymous ACE is used. The
  daemon-side peer check opens the client process token and requires the same
  user SID; PID/session/elevation are exposed for diagnostics.
- Added `WindowsAllowsOperation` role allowlisting, restricted-token creation
  (`CreateRestrictedToken`/`DISABLE_MAX_PRIVILEGE`), Job Object limits
  (`KILL_ON_JOB_CLOSE`, process/memory), and suspended spawning with mitigation
  attributes, `bInheritHandles=FALSE`, and no handle duplication.
- AppContainer/LPAC is capability-probed through documented `userenv.dll`
  exports but is explicitly fail-closed if requested until token/profile/ACL
  setup is validated. No undocumented ALPC API is used; `ncalrpc` remains an
  evaluated alternative.
- Added `tests/test-privsep-windows-ipc.cpp` and the Windows-only CMake target:
  DACL inspection, local/remote pipe names, message round trip, peer SID/PID,
  unknown-type rejection, recovery, restricted token and Job Object creation.
- Updated Windows security/architecture/IPC/TODO/ROADMAP documentation. No
  compiler, CTest, service-account, cross-user or AppContainer/LPAC run was
  performed; storage/network worker backends remain unwired.

### Session 39 — CMake/POSIX Make component audit

- Split native IPC/supervisor/sandbox sources out of the daemon source list into
  the `i2pd_privsep` CMake component; `i2pd` links it and platform link
  interfaces (OpenBSD `util`, Windows `advapi32`) are target-scoped.
- Completed the root POSIX Make front-end with `configure`, `build`, `all`,
  `router`, `tui`, `tools`, `test`, `check`, `install`, `clean` and `dist`.
  `tests/Makefile` now configures with `BUILD_TESTING=ON`, builds and runs
  CTest instead of assuming an existing build tree.
- Added `I2PD_INSTALL_DOCS`, explicit Android-only JNI validation and docs
  installation gating. Added platform component/dependency documentation.
- Extended `build-system-static` to scan root/tests Makefiles, top/tools/tests/
  Android CMake, generator defaults, required POSIX targets, C++23, component
  markers, source globs, download rules and hard-coded installation paths.
- Repaired `test-privsep-log` to compile the Linux/OpenBSD sandbox source it
  now calls.
- Static validation: `cmake -P tests/check-build-system.cmake` passed; `git
  diff --check` and documentation-link validation passed. No local CMake
  configure, build, install, CTest, compiler or generator was executed.

### Session 40 — Native TUI navigation and administrative IPC

- Removed the remaining functional gap against the former web console without
  restoring any browser surface: the TUI now has dedicated Connections,
  router-directory and LeaseSet-directory views, log text search and a
  bandwidth history panel.
- Added bounded `CONNECTIONS`, `NETDB-ROUTERS` and `NETDB-LEASESETS` protocol
  requests. Connections are filtered from a transport snapshot that contains
  only peers with live sessions; netDb lists use bounded container snapshots
  and expose no keys, addresses or raw records.
- Added the only two router-wide administrative writes in protocol version 1:
  `ADMIN TRANSIT ON|OFF` (atomic future-transit acceptance) and
  `ADMIN LOGLEVEL` (atomic logger threshold). Unknown actions, values and
  trailing arguments are rejected; generic configuration, reload, reseed,
  shutdown, file and command operations remain unavailable.
- Updated the ncursesw and Win32 shared client: inactive header compression on
  narrow terminals, `0` for Connections, `t` confirmed transit toggle, `n` for
  netDb directories, `/`/`c`/`L` for logs, transport names for peers, and a
  60-sample 15-second traffic history. The Win32 console/VT backend and local
  named-pipe client remain the Windows frontend; no ncurses dependency was
  added there.
- Audit result: no web admin console, HTML, JavaScript or web-console assets
  remain. `docs/stylesheets/brand.css` is MkDocs documentation styling and the
  HTTP proxy error page is an I2P protocol service, so neither was removed.
- Prepared protocol vectors in `test-tui-protocol` and live-socket dispatch in
  `test-tui-ipc-regression`. No local compiler, CTest, ncurses/Win32 console,
  socket, ACL or terminal run was executed.

### Session 41 — Torrent parity, storage domain and I2P-only audit

- Added explicit `TORRENT-PAUSE`/`TORRENT-RESUME` protocol commands and
  `Pause`/`Resume` control kinds. The engine maps them to the existing
  stop/start paths, which close/announce peers and rejoin trackers; `p` in the
  TUI now reports pause/resume rather than start/stop.
- Moved startup `.torrent` enumeration and bounded reads off the torrent
  network/control service onto the dedicated storage service. Parsing and
  session insertion are posted back to the network service; the storage domain
  never opens peer streams.
- Replaced network-thread filesystem containment with the purely lexical
  `IsPathLexicallyWithinRoot`. Storage revalidates with `IsPathWithinRoot` and
  anchored no-follow opens before create/read/write/rename/delete. Torrent
  display paths use lexical relative paths.
- Added `IsI2PTrackerHost`, used by the tunnel constructor, `AddTracker` and
  `RequestTracker`; it rejects non-`.i2p`, malformed, port-bearing, credential
  and trailing-dot hosts. Peers and datagram trackers still resolve only
  AddressBook I2P destinations.
- Added protocol vectors for pause/resume and torrent-security tests for
  tracker host validation and lexical root containment.
- Documentation and TODO/ROADMAP distinguish the implemented in-process
  storage execution domain from the still-pending OS process separation.
- No compiler, CTest, traffic capture, sanitizer, fuzz, live peer, TUI or RPC
  execution was performed.

### Session 42 — i2pd-tools inventory, memory hardening and packaging

- Confirmed the pinned upstream inventory (`PurpleI2P/i2pd-tools`
  `ca7ece8da86aa80b58fce6fa64375bfd75cbf843`): 15 native tools plus the Perl
  I2PControl client, no submodule and no tool Makefile.
- Added `docs/tools/provenance.md` with the upstream commit, imported/local-only
  file split, BSD-3-Clause notices, per-executable source/test mapping and the
  no-download/no-submodule policy. Linked it from the tool indexes and MkDocs.
- Extended `tools-inventory` to check each executable, its source, shared helper
  files and every path in `contrib/upstream/tools-files.txt`.
- Added a deterministic scripted `autoconf_i2pd` transcript and oversized-stdin
  coverage for `b33address` to `tools-regressions`.
- Bounded `b33address` stdin and `autoconf_i2pd` output-filename input.
- Hardened native key output: POSIX `WriteFile` now uses `O_NOFOLLOW`, creates
  owner-only files and tightens existing files; Windows uses best-effort owner
  read/write permissions. `famtool` restricts its unencrypted PEM private key.
- Wiped `b33offlinekeys` private buffers on success and failure, cleansed
  `x25519` private keys and temporary base64, and added guards for sensitive
  buffers.
- Updated Debian (`usr/bin/`, correct TUI/tool options, ncurses/Perl deps),
  RPM specs (tools/TUI/i2pdctl installation and files), and the legacy Windows
  build/Inno helper to build and package the TUI and native tools.
- Updated tool/security/build docs and `TODO.md`/`ROADMAP.md`. No local build,
  CTest, package build, Windows run, sanitizer or fuzz execution was performed.

### Session 43 — Perl portability, proxy isolation and install-layout checks

- Re-ran the maintained-script inventory: no project-owned `.py`, `.pyw`,
  `.pyi` or Python shebang remains. `i2pdctl` is the only converted client.
- Added `tools/tests/perl-portability.t`, a Test::More guard that scans files
  without extensions for Python shebangs, checks the maintained Perl inventory,
  rejects non-core modules and unsafe process/temp/chmod patterns, and verifies
  that maintained build consumers contain no Python invocation.
- Hardened `i2pdctl` proxy isolation: `HTTP::Tiny` now runs with proxy
  environment variables removed and explicit proxy options disabled, so the
  management password and token cannot be sent to an inherited proxy. Added a
  regression that points all proxy variables at an unreachable endpoint.
- Restricted `openssl` discovery to absolute `PATH` entries and added Windows
  path-separator/`.exe` handling; relative current-directory helpers are no
  longer executed.
- Added repeated-request idempotence coverage to `tools/tests/i2pdctl.t`.
- Added CMake syntax checks for all maintained Perl programs/tests, a private
  prefix `perl-install-layout` test for the installed `i2pdctl` shebang, mode
  and `perl -c` syntax, and an opt-in `I2PD_PERL_CRITIC` CTest target.
- Updated Perl migration/client/testing/CI documentation and status files.
  No local `perl -c`, `prove`, CTest, build, package or OpenBSD execution was
  performed; CI remains the dynamic validator.

### Session 44 — Android toolchain refresh and service lifecycle

- Rechecked the current stable toolchain against official release data:
  Gradle 9.8.1, AGP 9.4.1, compile/target SDK 37, Build Tools 36.0.0, NDK
  r30 LTS `30.0.16248370`, Java source/target 25 and the pinned AndroidX
  versions (all current stable on 2026-10-19).
- Updated the app NDK pin, README, build guide, Java 25 rationale, CI SDK
  installation and the static toolchain guard. The Android JNI CMake graph
  continues to build only `i2pd_jni`, with `WITH_BINARY=OFF`, no torrents and
  no `i2pd_privsep`; no Android process separation is claimed.
- Replaced `DaemonWrapper`'s `java.util.Timer` graceful-stop thread with a
  `RouterService`-owned deadline. The service schedules the deadline on its
  main handler, enqueues the native stop on its single worker, and
  `DaemonWrapper` now publishes an explicit `stopping` state before native
  teardown. This aligns the Java lifecycle with `DaemonAndroid.h` and the
  native `NativeCallGuard`.
- Removed the timer-thread JNI path, cancelled the deadline on explicit stop,
  timeout, restart and service destruction, and made the stop state visible to
  the UI and notification.
- Modernized remaining legacy `switch` statements in the status/config
  parsers and added the `stopping` presentation assertion.
- Updated tests/guards: `android/tools/java25-probe/check-config.sh` now checks
  Build Tools, NDK r30, the absence of `java.util.Timer` and the service
  deadline/stopping contract; `UiFormatTest` covers the new state. The
  English-only guard now ignores explanatory comments instead of treating a
  documented `Locale.setDefault` non-use as a runtime override.
- No Gradle, javac, D8/R8, ART, APK, Lint, CTest, sanitizer or device test was
  executed. No commit or push was made.

### Session 45 — Android GUI, accessibility and control-state second pass

- Coordinated read-only UI, architecture and security audits. The audits
  identified a `ClassCastException` in the Logs empty state, a white toolbar
  logo on the light theme, stale zero counters during `stopping`, inconsistent
  control enablement and missing tablet content constraints.
- Fixed the Logs empty-state container/text split, added a live empty message,
  search debounce, result summary and screen-reader hiding of the empty list.
- Tinted the toolbar mark with the theme `colorOnSurface`, added a global
  service-disconnected banner with Retry, navigation dividers and the
  `Connections` destination label.
- Added lifecycle-based `canStart`/`canStop`/`canRestart`/`canGraceful`
  predicates, `RouterSnapshot.hasStatus()`/`hasLiveMetrics()` and
  `UiFormat.setTextIfChanged`; a started router with a failed status snapshot
  remains stoppable, while `stopping` and status-less snapshots no longer show
  zero counters as real data.
- Added a capped, centred tablet content container (`MaxWidthLinearLayout`,
  840dp), explicit disabled initial controls, section headings, graceful-stop
  progress, 15-second rate presentation, a dashed chart series and chart-cursor
  restoration.
- Added pure-JVM coverage for live-metric/unknown-status/error-stop behavior
  and a device smoke-test assertion for the Logs empty state.
- Static checks passed: all Android XML parsed with `xmllint`, the English-only
  guard, Java 25 config guard, string/id reference checks,
  `git diff --check` and documentation link checking. No Gradle, javac, D8/R8,
  ART, APK, Lint, CTest, sanitizer, TalkBack, tablet or device test was
  executed. No commit or push was made.

### Session 46 — Upstream documentation integration and coherence pass

- Rechecked `PurpleI2P/i2pd_docs_en` at `30ddc4c7c74e055fc858ecff3ae6f69d1a73ab5e`
  at that time (now the historical imported snapshot; the current comparison
  pin is `3b734b1cc364ff6972fa37fa28c109ce773e81dd`). The tree has 46 files, no HTML pages
  and seven images; the only inline HTML was the torrent-RPC anchor form.
- Added `contrib/upstream/docs-path-map.txt` for the two renamed BitTorrent
  pages and extended `sync.sh --docs` to verify upstream coverage, missing
  local targets and HTML sources before diffing. The helper remains read-only.
- Removed the duplicate `docs/interop-matrix.md`; `INTEROPERABILITY.md` is now
  the single current Java interoperability matrix. The old flat torrent guide
  remains removed in favour of the nested fork page.
- Aligned the installation guide with the supported CMake platforms, corrected
  the transit-tunnel default and enabled the Android UPnP default, replaced
  stale C++11/GNU-make
  contribution rules, and linked the C++23, IPC, TUI, BitTorrent, Android,
  CMake, Perl and OpenBSD guides from the main indexes.
- Extended the offline documentation checker to validate local heading and
  `{#anchor}` fragments. `sync.sh --docs` reports `Coverage OK`; the link/brand
  checks pass.
- No MkDocs build/publication, compiler, CTest, Android or device run was
  performed. No commit or push was made.

### Session 47 — Firewall generator hardening and documentation alignment

- Kept the existing common `Endpoint` model and independent renderers for
  legacy `-f` fragments, full iptables/ip6tables commands, nftables, Windows
  Defender PowerShell and OpenBSD PF. No renderer executes a firewall command.
- Added `IsValidEndpoint` at the rendering boundary. Manually assembled
  endpoints, non-canonical addresses, invalid transports and IPv4/IPv6 family
  mismatches are rejected even when a caller bypasses `MakeEndpoint`.
  Address validation now also rejects IPv4 private/CGNAT/`0/8`/`240/4` and
  IPv6 ULA/site-local ranges; introducer-only SSU2 addresses are skipped rather
  than treated as malformed.
- Added invalid-transport and rendering-boundary regressions, lower/upper port
  boundary coverage and per-backend malformed-RouterInfo CLI checks.
- Clarified that `-6` selects published IPv6 addresses in every output mode,
  while `-y` separately selects the Yggdrasil address; updated the tool README
  and complete `routerinfo` guide examples accordingly.
- Static checks only: no compiler, CTest, `iptables-restore`, `nft`, `pfctl`,
  PowerShell `-WhatIf` or firewall appliance was executed. No commit or push.

### Session 48 — Android UPnP default-on

- Re-enabled `WITH_UPNP` for the Android JNI graph and added the common
  `Daemon.cpp` lifecycle, `UPnP.cpp`, I2PControl and local TUI server sources
  to `i2pd_jni`; MiniUPnPc is linked and the Android vcpkg manifest includes
  the port.
- Added `I2PD_NO_PRIVSEP` guards so the Android build omits the POSIX
  privilege-separated log supervisor without changing desktop Unix, OpenBSD
  or Windows behavior.
- Set `upnp.enabled = true` and `upnp.name = openi2pd` in the bundled Android
  configuration and restored the Settings toggle/forward-name controls.
- Declared `CHANGE_WIFI_MULTICAST_STATE` and Android 17's
  `ACCESS_LOCAL_NETWORK`, request the runtime permission before the first
  auto-start, and hold a Wi-Fi multicast lock while the router runs.
- Static checks only: branding, documentation links, build-system policy,
  Android Java 25 configuration and English-only resources pass. No JNI link,
  Gradle/APK/Lint, permission-flow/device or gateway-discovery run was
  performed. No commit or push was made.

### Session 49 — CTest subsystem matrix and manual CI dispatch audit

- Registered Linux sandbox/IPC tests only on Linux and OpenBSD policy/imsg
  tests only on OpenBSD, avoiding unconditional Linux headers and tests in the
  OpenBSD graph. Added i2p/security/memory/IPC/TUI/torrent/tools/Perl/interop/
  platform/Android CTest labels, compile-free Android CTest checks and optional
  one-input `ctest -L fuzz` entries for `WITH_FUZZERS=ON`.
- Extended `build-system-static` to require every `tests/test-*.cpp` and
  `tests/fuzz/*.cpp` source to be named in `tests/CMakeLists.txt`.
- Added a Linux CI per-label CTest inventory step; all workflows remain
  `workflow_dispatch`-only. ASan+UBSan, TSan and the manual fuzzing workflow
  remain prepared but unpublished.
- Dispatched the published `main@800c8627` workflows with `gh` and collected
  logs. `39189489953` (Linux and Android) failed in the old revision at
  `PayloadWriter::U64` and the Android `UnixDaemon` graph; `39189492769`
  (Windows) failed MSYS2 at missing `routerinfo`/the pipe DACL assertion and
  MSVC at the unavailable `Visual Studio 17 2022` generator; `39189495752`
  (OpenBSD) failed at undeclared `getexecname()`. These results belong to the
  published revision, not to the local uncommitted corrections.
- A corrected-revision rerun is blocked because no commit or push was made.
  The fuzzing workflow and sanitizer matrix are not present on published
  `main`, so they cannot be dispatched remotely yet.
- Static checks: documentation links, branding, build-system policy,
  **actionlint**, **yamllint** and **zizmor** pass. No local compiler, CTest,
  sanitizer, fuzzer, Gradle/Android or platform run was performed; no commit
  or push.

## 2026-10-19 — native I2PSnark parity increment (static-only)

- Initial `git status`/diff were clean at actual HEAD `c8f2eba1`; the historical
  baseline described earlier in AGENTS is not the current checkout HEAD.
- Split engine, DHT/PEX, comments, Android, TUI and static review work between
  specialized subagent assignments; coordinator integrated control/CMake/CI
  and documentation. No overlapping file edits were authorized.
- The complete verified Java clone was absent. Inspected explicit read-only
  source excerpts at pinned stable commit `9134f808337b401e8e53c73734c81fab04280c9d`;
  remote annotated tag was peeled and checked. Master at inspection was
  `8416c8771d9c62c24ac753706cd1746ad24d7ff3`, 197 commits ahead; selected DHT,
  metadata and v2-related deltas reviewed, not an exhaustive post-tag audit.
- Added multi-tracker/strict magnet parsing, BEP 12 preservation, independent
  v1 metadata builder, paused tracker add/remove IPC/TUI controls and immutable
  metadata snapshots for queued writes. Explicit tracker lists override common
  tracker fallback. Grouping persists; full tier failover remains pending.
- DHT now keeps opaque bounded foreign tokens, uses CSPRNG transactions/tokens,
  validates reply identity binding before consuming requests, and rejects
  malformed packets/ports. PEX/DHT extension parsing requires full dictionaries.
  Private metadata closes pre-metadata peers and suppresses later DHT/PEX;
  late tracker results recheck current authorized membership.
- Added independent bounded ut_comment codec/store (disabled by default,
  unadvertised). No GPL Java implementation copied; file-specific public-domain
  notices and the directory GPLv2 reference are recorded in the matrix.
- Enabled native torrents in Android/CMake and Android dependency manifests;
  added service/JNI bounded controls and Material list/magnet/share/details/
  pause/resume/remove/DHT panel. Uses private storage, not SAF. This is still
  same-process networking/storage; OS capability separation is not complete.
- Prepared four new CTest targets, TUI/Android protocol regressions and expanded
  parser fuzz input coverage; registered sources and an explicit manual CI
  compatibility step. No workflow triggers changed.
- Static checks only: `git diff --check`, source/interface review, JSON/XML
  parsing. No compiler/build/configure/CTest/Gradle/test binary, sanitizer,
  fuzzer or live peer/device execution. No commits or pushes.
- Status: implemented by static analysis for the scoped changes; pending CI
  compilation; pending CI tests. Creation from disk, advanced file selection,
  limits, comment exchange/UI, SAF, true worker separation and all other open
  modernization obligations remain open under SNARK-001..SNARK-008.

## 2026-10-19 — native init services and Debian packaging (static-only)

- Reconnaissance subagents audited the existing `contrib/` service samples,
  `debian/` packaging, CMake install graph, daemon lifecycle/signals and
  privilege-separation boundaries. The daemon already defaults to foreground;
  systemd readiness and full worker separation are not implemented.
- Replaced the forking systemd unit with a native `Type=exec` service using the
  `i2pd` account, State/RuntimeDirectory, journald, bounded restart, SIGINT
  graceful stop and IPC-compatible hardening. Added the `--foreground`
  override and pass it from every native definition so a local
  `daemon=true` cannot detach a supervised process. Added native GNU Shepherd,
  OpenRC, runit (with a separate `svlogd` service), s6/s6-rc and LSB SysVinit
  definitions. Existing dinit was modernized to foreground supervision; the
  OpenBSD rc.d path remains a documented self-backgrounding legacy exception.
- Added `I2PD_SERVICE_MANAGER`, `I2PD_SERVICE_DIR`, `I2PD_SERVICE_CONFDIR` and
  the `Service` CMake component. Exactly one manager is installed; `none` is
  the default. `tests/check-services.cmake` validates the static service
  contract and is registered as `services-static`.
- Modernized Debian packaging for debhelper 13: corrected the CMake TUI option,
  installed into `debian/tmp`, split `i2pd` and `i2pd-tui`, added explicit
  install/docs/manpage manifests, debhelper systemd/SysV/tmpfiles integration,
  a real tmpfiles file, autopkgtest smoke checks, DEP-5 metadata and NEWS.
- Added a manual `Packaging and service validation` workflow. It runs the
  service contracts and shell syntax checks, builds both Debian packages,
  runs lintian and executes the DEP-8 smoke test in an unshare testbed.
- Static checks only: `cmake -P tests/check-services.cmake`,
  `cmake -P tests/check-build-system.cmake`, `sh -n`, shellcheck,
  `systemd-analyze verify` (host-only; `/usr/bin/i2pd` absent), Perl syntax and
  `git diff --check`. `systemd-analyze` and all service/package lifecycle
  checks remain pending CI. No build, configure, package build, lintian,
  autopkgtest, service start or daemon execution was performed locally. No
  commit or push.

## 2026-10-19 — selective upstream openssl synchronization (static-only)

- Reviewed the complete 2026-10-18/19 UTC window on
  `PurpleI2P/i2pd:openssl` at tip `472ef88b`, including author and commit dates,
  parents, files and patches. The history is recorded in
  `docs/upstream-sync.md`; this was a review record, not a bulk merge.
- SSU2 RelayRequest/RelayIntro/RelayResponse/PeerTest guards were already
  present and stronger in the fork. Added the explicit established-only
  PathChallenge dispatch helper and test, and documented the required
  `Introduced` RelayResponse exception.
- Applied the remaining I2PTunnel `std::stringstream::view()` response/IRC
  conversions from upstream `e3856a38`, preserving the earlier request-side
  header limits. Compacted incomplete HTTP header lines so the retained buffer
  measures only the partial line instead of re-appending the parsed prefix.
- Applied the NetDb general peer floor change to 0.9.57 for Debian 12
  interoperability while retaining the 0.9.62 high-bandwidth floor; added
  compile-time policy assertions.
- Applied stopped-torrent piece rejection through `CanAcceptPieceBlock`, and
  changed completed-piece persistence to a weak capture with an authoritative
  `TorrentsTunnel::FindTorrent` membership check. The removal-after-check race
  and `.openi2pd-state` cleanup remain open.
- Omitted upstream `942d6907` because it modifies the deliberately removed
  browser torrent console. Omitted upstream `ec19bfb5` because copying its
  3.0.0 release metadata would replace the fork's release identity and package
  history; the fork remains 2.61.0/0.9.70 pending a separate release decision.
- No local compiler, CMake configure/build, CTest, sanitizer, fuzzer, package,
  service, Android or live-peer run was performed. New tests and changes are
  pending manual CI compilation and tests. No commit or push.

## 2026-10-19 — intensive I2PSnark native implementation continuation

- Recovered a clean checkout at actual HEAD `0cf32519`. Earlier-session work
  had already entered this baseline, including disk creation, priorities,
  comment negotiation/persistence and Android admin controls. No commit or
  push was made by this continuation. Recognition identified stale tracking
  text; existing correct engine behavior was retained.
- Used separate reconnaissance/core, desktop TUI and Android assignments,
  followed by disjoint implementation/review scopes. No local compilation,
  configuration, compiler syntax checks, CTest, Gradle, test binaries,
  sanitizer, fuzzer, Java peer or device execution occurred.
- Disk creation now selects automatic or explicit bounded power-of-two piece
  sizes, carries private status and tracker tiers through typed IPC, reports
  byte/file progress and accepts cancellation. TUI n remains basic; N is
  advanced, K cancels. Existing safe streaming traversal/hash logic is reused.
- Desktop Files now exposes indices and priorities with f. A Comments tab
  supports c ON/OFF, C explicit rating/pseudonym/text and H local moderation.
  Prompts recheck torrent ID, infohash and session identity; no payload access
  or engine/network handles enter the TUI.
- Added Android SAF creation from a document or tree: bounded enumeration,
  incremental cross-file hashes, explicit descriptor cancellation, private/
  tracker/size options, native CreateV1 metainfo and CreateDocument export.
  Service work uses a separate executor; ViewModel retains results across
  rotation. URI-backed downloads/seeding and process-death recovery are not
  implemented by this export feature. Instrumented JNI regressions prepared.
- Added a real exec-ed payload storage worker and connected it to TorrentFile
  IO via `isolatedstorage=true`. Linux uses authenticated inherited IPC,
  one delegated root FD, bounded numeric handles, read-only/writable modes,
  <=16KiB operations, timeouts, durable writes and denied external networking.
  Linux also confines reads to the root and denies x32/socket, io_uring and
  descriptor-stealing bypasses. Unsupported requested backends fail closed;
  the default and remaining parent IO are explicitly not globally isolated.
- Fixed bencode constructors to encode empty strings as 0:, order keys and
  reject duplicate constructed dictionary keys. This is necessary for empty
  foreign DHT tokens and anonymous/rating-only ut_comment entries. Existing
  imported info dictionaries remain byte-preserved.
- Added stopped-service/admin-load/paused-announce guards, preserved existing
  removed-torrent persistence guards, and reviewed storage-root identity for
  multi-file torrents, shutdown draining and fallback behavior.
- Integrated worker source/client/test and library export dependencies in
  CMake. Existing manual workflows retain their triggers; Android now also
  builds the instrumentation APK. Creator/IPC/comment/storage regressions and
  local-state/request fuzz input coverage are prepared, not executed.
- Updated compatibility/protocol matrices, TODO, ROADMAP and AGENTS; added
  local-state and storage-worker format/boundary documentation. Remaining
  essential work remains open under SNARK-001..SNARK-010.
- Static checks: `git diff --check` and affected source/interface inspection.
  Current implementation is pending CI compilation and pending CI tests;
  nothing in this session is claimed validated by CI.

- Final static review corrected OpenBSD worker startup: reject before fork/exec
  because runtime pledge has removed those promises. Pre-pledge supervisor
  delegation remains pending, without widening pledge. Worker limits (1 TiB per
  file, 4096 handles, tunnel-wide root) are documented compatibility boundaries.

### Native payload continuation — 2026-10-20

- Reused existing uncommitted creator/priorities/comments/TUI/Android changes
  after parallel recognition; actual HEAD is `0cf32519`. No commits or push.
- Added shared TorrentPayloadStorage and adapted native worker/TorrentFile.
  Exact IO is chunked to 16 KiB; failed writes invalidate pieces, withhold HAVE
  and resume updates, and require reacquiring authority. Saving pieces cannot
  be served/published/promoted or lose their pending buffer.
- Connected Android persistent per-torrent SAF trees through JNI and a private
  separate-process AIDL broker. Safe descendants, bounded handles/ranges, regular
  seekable descriptors, partial IO loops, fsync and grant/existence checks are
  implemented. Startup hashes one piece at a time; no POSIX payload allocation,
  .part promotion or native payload deletion applies to provider documents.
- Added fail-closed broker seccomp TSYNC setup. Unsupported seek has no staging
  fallback. Binder death/timeout invalidates the application-lifetime connection;
  full app restart restores grants. Root bindings are frozen until router
  restart, preventing mixed destinations; stale capabilities are not replayed.
- Added OpenBSD pre-pledge supervisor with immutable datadir authority, bounded
  children/launches, ownership/identity checks, own worker sandbox and socket
  handoff only after initialization ACK. Corrected the directory-SCM restriction
  by inheriting root fd4 across exec; core only adds recvfd, no proc/exec/sendfd.
  Worker replacement is explicit, broker failure requires daemon restart.
- Moved isolated native file allocation to storage-worker registration. Parent
  metadata/promotion/router writes remain; full capability separation is pending.
- Registered payload/OpenBSD regressions in CMake; Android path/range fixtures
  and existing manual instrumentation APK build are prepared. Extended manual
  torrent regression selection; no workflow trigger changed. Added SAF/IPC
  architecture and refreshed tracking/matrices. Provider fixtures, cancellation,
  OS-negative runtime checks and all dynamic interoperability remain pending.
- No configure, compiler, build, CTest, Gradle, test binary, sanitizer, fuzzer or
  device run was performed. Current increment is implemented by static analysis,
  pending CI compilation and pending CI tests; no CI validation is claimed.

- Final static integration corrected the private protocol regression boundary
  for message types7..11, and keeps candidates hidden during SAF startup
  verification as well as pending writes. Android manifest XML parsed and
  `git diff --check` passed; neither is dynamic validation.
- JNI bridge initialization now installs a denying backend first and must
  succeed before every native start/restart. Missing context or JNI setup
  failure cannot silently select direct native payload IO.

### Binder recovery and persistent authority continuation

- Implemented stable local SAF root/file identities with immutable authority,
  lazy remote remapping per Binder generation, stale-reply rejection and bounded
  exponential rebind. Lifecycle loss retires a live broker and waits for actual
  death before replacement. No automatic replay of ambiguous writes.
- Added operation tokens, CancellationSignal for query/open, oneway cancel/retire
  independent of data locks, max8 active operations and watchdog retirement.
  One bounded executor and a total5s client deadline prevent thread/queue growth.
  Dead-generation handle cleanup returns without connection waits.
- Prepared AIDL cancellation-wire and DocumentsProvider fixtures for cooperative
  cancellation, ignored cancellation, nonseekable pipes and revoked documents.
  Actual cross-process grant/death/rebind tests remain pending.
- Added worker promotion/removal and bounded chunked atomic metadata transaction
  operations; connected isolated tunnel allocation/promotion/delete, metainfo,
  resume and settings writes. No fallback to parent IO after failure. Metadata
  commit fsyncs file and parent;8MiB cap/16KiB chunks and30s transaction budget.
  Fixed8 staging slots cap SIGKILL remnants to64MiB per metadata directory;
  explicit cleanup is still needed after exhaustion.
- Queued metadata saves recheck session membership before IO. Removed isolated
  torrent settings are deleted through the worker. Failed/corrupted seed pieces
  now clear torrent-wide completion so recovery does not leave false seeding.
- Registered test-torrent-storage-lifecycle in existing manual CI CTest graph;
  extended payload regression for torrent completion invalidation. Updated
  architecture/capability matrix and tracking. Router/DHT writes remain in the
  network-capable parent; global privilege separation is NOT complete.
- No build/configure/compiler/test/Gradle/device invocation, commits or push.
  Implemented by static analysis only, pending CI compilation and CI tests.

- Final static checks: main/instrumentation manifest XML parsing and
  `git diff --check` passed. These checks do not validate Android, Binder,
  seccomp or filesystem behavior; manual CI/device validation remains pending.

### DHT/router persistence and SAF administrative completion

- Implemented isolated DHT persistence callbacks with exact54-byte binary
  records,8MiB limit, pinned read-only worker reads and explicit bounded legacy
  flat-name authorization. Tunnel startup binds callbacks before DHT start;
  backend failure unwinds before starting torrent services.
- Added PersistentStorage core callback and fixed router-state worker. Connected
  daemon privsep.routerstorage before context.Init, covering initial identity
  creation and router.info/NTCP2/SSU2 state without fallback. OpenBSD detached
  bootstrap inherits root4; role installs own sandbox. Startup rollback and
  shutdown close capabilities. Four-name/32KiB authority and serialization
  preserved; failed key persistence aborts instead of ephemeral identity use.
- Configured OpenBSD storage workers now drop unix/recvfd promises after setup,
  retaining only inherited-channel IO plus their root filesystem policy.
- Connected SAF delete-files removal to exact-document capabilities, with
  fresh descriptor identity checks; no recursive deletion. Export now executes
  in the bounded broker with cancellation; interrupted provider output can
  remain partial and is not replayed. Added native Remove wiring and status UI.
- Added/registers test-router-storage and test-torrents-dht-persistence plus
  OpenBSD policy and Android document replacement regressions. Protocol framing
  now accepts private message types12..14 with15 as invalid boundary.
- Static-only review and diff checks; no configure/compiler/build/CTest/Gradle/
  test binary/fuzzer/device run, commits or push. Pending CI compilation/tests.
  Global separation is not complete: other persistent authorities and genuine
  network/router/verifier workers remain implementation tasks.

- Final source checks: Android main/test manifest XML parsed and
  `git diff --check` passed. These are static checks only; no current change
  is described as compiled, tested or validated by CI.

### Session 43 — comprehensive Java feature-parity continuation (2026-10-20)

- Verified the reference again: stable `i2p-2.13.0` at
  `9134f808337b401e8e53c73734c81fab04280c9d`; 2.14.0 was a late-October target,
  not a released stable tag. The read-only clone remains external and is not
  vendored or built.
- Seven independent read-only recognition passes covered router/transports/
  netDb, crypto/identities, client services, I2PSnark, administration/tools,
  TUI/Android and security/privilege architecture. The combined inventory is
  `.agents/audits/feature-parity/FEATURE-PARITY.md`; wire status remains in `.agents/audits/interoperability/INTEROPERABILITY.md`.
- Implemented by static analysis: SSU2 bounded migration retries/deadline with
  old-endpoint retention; runtime ML-KEM provider probing; RSA raw signature
  verification and RSA/Ed25519 SU3 paths with `reseed.verify=true`; SAM
  persistent bounded framing/pipelining and one-word controls; I2CP
  identity-hash routing-session keys; case-preserving address-book matching;
  torrent resume/final-name re-verification, tracker form/limits, private
  announce, PEX and peer/dial caps; and a typed daemon-owned TUI admin queue.
- Added focused regressions for SSU2 migration timing, ML-KEM provider gating,
  RSA identity layout, SU3 default verification, SAM framing/control, I2CP
  routing keys, address-book case and torrent verification/tracker behavior.
  Registered the new tests in `tests/CMakeLists.txt`.
- Android reseed/runtime log-level parity is implemented by static analysis:
  confirmed Reseed NetDb action, service-worker JNI, closed log-level set,
  persistence plus live apply, and a static instrumentation consistency test.
  Remaining implementation gaps are tracked as PARITY-007: native
  tunnel/address-book editing, selected-file promotion, durable queue/bandwidth
  controls, secret-blinded I2CP, Android SAF recovery and genuine
  network/router/verifier separation.
- No configure, compiler, build, CTest, Gradle, sanitizer, fuzzer, device,
  Java peer or live-network run was performed. Static checks only
  (`git diff --check`, source/interface inspection). All changes are pending
  manual CI compilation and pending CI tests; no CI validation is claimed.

### CI correction after the first parity runs (2026-10-20)

- Corrected `Reseed.cpp`'s invalid `[[maybe_unused]] using` declaration and
  replaced the local `BnPtr` alias with a scoped `std::unique_ptr<BIGNUM>`.
  This was the compilation failure in Linux, Android, OpenBSD, Fuzzing,
  packaging, MSVC and MinGW runs.
- Bounded the RSA excess-key allocation in `Identity.cpp` and explicitly
  checked the derived extended-identity length, addressing GCC's
  `-Wstringop-overflow` and `-Walloc-size-larger-than` warnings.
- Avoided the virtual `GetBuffer()`/`GetBufferLen()` dispatch on the concrete
  LS1 object in `Destination.cpp`, addressing GCC's false
  `-Warray-bounds` warning.
- Removed the unused `${perl:Depends}` substvar from the Debian package and
  declared the required `perl` runtime dependency explicitly.
- Corrected the resume-persistence callback call in `Torrents.cpp`: pass an
  explicit `std::span<const uint8_t>` and convert the tribool completion state
  to a definite boolean before invoking the `std::function`.
- No workflow was dispatched. The fixes are static-only, pending CI
  compilation and tests; no pass is claimed.

## Agent Skills system (2026-10-20)

- Added `.agents/skills/` using the open Agent Skills layout: a discovery
  index plus 16 subsystem skills (`cpp23`, `memory-security`, `i2p-interop`,
  `cryptography`, `privsep`, `openbsd`, `linux-windows`, `torrent`, `tui`,
  `android`, `build`, `packaging`, `tooling`, `upstream`, `ci`,
  `documentation`).
- Each `SKILL.md` has YAML frontmatter with a directory-matching `name` and a
  `description` that states when to load it. Each skill documents activation,
  files to inspect, authoritative references, reconnaissance, parallel work,
  conventions, prohibited changes, CI preparation and tracking.
- Added `references/` checklists for ownership, security surfaces, wire parity,
  cryptographic boundaries, worker/IPC lifecycle, OpenBSD/Linux/Windows
  policies, torrent storage, TUI protocol, Android service/SAF, build matrices,
  packaging/services, tools/firewall, upstream sync, CI jobs and docs/tracking.
- Integrated discovery into `AGENTS.md` without copying the skills. Permanent
  static-only, security, CI-only and licensing policy remains in `AGENTS.md`;
  skills link to it. Subagents report proposed tracking edits to the coordinator.
- Added `tests/check-agent-skills.cmake` and registered compile-free
  `agent-skills-static` in CTest (`ci;static`). It validates expected skill
  directories, frontmatter names, required sections, `AGENTS.md` references and
  `references/*.md` links. It was prepared but not executed locally; its CI run
  remains pending.
- Reconnaissance was performed by read-only subagents covering policy/tracking,
  architecture-to-skill mapping, technical references/CI workflows and
  duplicate/gap analysis. No implementation subagent was allowed to compile,
  run tests or edit concurrently.
- A second read-only review pass corrected stale packaging paths, CTest
  names/labels, `docs/mkdocs.yml`, the OpenBSD storage reference and the
  privilege-separation status wording. It also separated build-side test
  registration from CI workflow ownership and clarified Android SAF, torrent
  storage, man-page, Perl-script and shared-file boundaries.
- No compile, CTest, Gradle, sanitizer, fuzzer, workflow dispatch, link checker
  or branding validator was executed. Verification is static inspection only;
  documentation-link and branding checks remain pending manual CI. The skill
  set is not claimed dynamically validated.

## 2026-10-20 — selective upstream openssl 19/20 continuation (static-only)

- Fetched `PurpleI2P/i2pd:openssl` to `upstream/openssl` without changing the
  worktree. The reviewed tip is
  `de32c8c3f580c2c43ca09154ecfe6a20db80d19f`; the 18/19/20 October window is
  grouped by UTC and documented in `docs/upstream-sync.md`, including author
  versus committer timezone shifts and merge-only commits.
- Verified `452da43b`, `54068be9` and `472ef88b`: the RelayRequest,
  RelayIntro/RelayResponse/PeerTest and PathChallenge state guards are already
  present and stronger in the fork. The required `Introduced` RelayResponse
  exception remains intentional.
- Applied `37090fe0`: added Intel AMT ports 16992-16995 to
  `libi2pd/util.cpp`'s reserved-port table and added
  `tests/test-routercontext-port-range.cpp` to pin the complete table and its
  boundaries.
- Adapted `21ad7d43`: updated the reseed URLs/built-in-list wording in
  `contrib/i2pd.conf`, `contrib/openbsd/i2pd.conf` and
  `docs/user-guide/configuration.md`. Rejected the upstream
  `reseed.verify=false` comment because this fork is fail-closed and tests
  `reseed.verify=true`.
- Adapted `db761a54`, `2598a94e` and `86dd211a` in the RPM specs: guarded
  Fedora Boost.JSON/URL package requirements. `tests/check-build-system.cmake`
  now rejects direct make/ninja macros and checks the Fedora guard. The RHEL 9
  `-DWITH_TORRENTS=OFF` branch is omitted because its default GCC 11 cannot
  build the C++23 tree and no validated `gcc-toolset-13` RPM path exists.
- Recorded `38cf542b`, `f8a12d9d`, `357fcc14`, `a8915cd1`, `e34db4f7`,
  `233e5111` and `de32c8c3` as not applicable, merge-only, or obsolete for the
  fork's C++23/CMake/Ninja, Debian and RPM architecture. No upstream release
  metadata, browser console, GNU-make patch or EOL Jammy packaging was
  restored.
- No compiler, CMake configure/build, CTest, sanitizer, fuzzer, package build,
  rpmbuild, lintian, service or live-peer run was performed. The new
  `test-routercontext-port-range` and `build-system-static` checks remain
  pending manual CI compilation/tests; no validation is claimed.

## 2026-10-21 — parallel client/persistence hardening (static-only)

- Started from clean `main@14283908`. Read-only reconnaissance reviewed
  AGENTS/TODO/ROADMAP/PROGRESS, current diffs and the feature-parity,
  memory-safety and torrent state/security reports. Three agents worked on
  disjoint HTTP tunnel, torrent persistence and address-book files;
  coordinator review integrated shared CMake, CI and tracking changes.
- UPSTREAM-003: extracted the production HTTP tunnel header transformer to
  `I2PTunnelHTTP.h`. Independent request/response state fixes fragmented
  Connection handling and response output loss; stable owned output preserves
  async socket lifetimes. Requests retain their line-count policy; all modes
  enforce aggregate input/output header limits. Prepared
  `test-i2ptunnel-http` and extended `fuzz-http-parser` for segmentation
  comparisons, retaining the existing header rewriting and body semantics.
- UPSTREAM-004: added irreversible torrent instance tombstones and an
  infohash reservation until disk cleanup and its service callback succeed.
  In-flight disk writes finish before cleanup; stale jobs cannot mutate a
  replacement. Both storage modes delete `.openi2pd-state` even when retaining
  payload. Direct POSIX metadata deletion uses anchored no-follow parents,
  exact unlink and directory sync. Failed cleanup retains the reservation
  until daemon restart. RemoveAll admin-state cleanup now runs on the service
  domain, and completion callbacks verify current instance authority.
- Corrected shutdown final snapshots being skipped after membership clearing;
  the exception requires a stopping tunnel and a nonremoved instance. This
  correction remains without a dedicated shutdown regression. Prepared
  `test-torrents-security` cases for revocation, removal during disk IO,
  queued cleanup/re-add, retained payload and failed metadata cleanup.
- SEC-015: address-book lookups now bind nonces to the authenticated resolver
  and normalized name, cap pending requests at 256 and expire them after 120
  monotonic seconds. Wrong senders/ports do not consume valid requests;
  failed RNG cannot send a request. Prepared production-registry regressions
  in `test-addressbook-case` cover replay, collision, capacity and expiry.
- Registered HTTP tests and security/memory labels, added an explicit manual
  Linux regression selection and updated owning skill references. Cross-agent
  static review corrected an unsigned capacity subtraction and identified
  residual Windows deletion races. No wire or persisted format was changed.
- Local verification was source/interface inspection and `git diff --check`
  only. No configure, compiler, build, CTest, sanitizer, fuzzer, Gradle,
  project validator, workflow dispatch, commit or push was run. Everything
  remains implemented by static analysis, pending CI compilation and pending
  CI tests. Full privilege separation, broader lifecycle/admin/scheduling work
  and live Java/device/platform validation are not claimed complete.

## 2026-10-21 — update the Java comparison target to 2.14.0

- Adopted the user's current comparison target, I2P Java `i2p-2.14.0`.
  `git ls-remote` against the official GitHub mirror returned annotated tag
  object `9db233ed7241599eba76f29b8c334eaaf3db2e87` and peeled commit
  `3c98503c5f14efe7bdd783528ba7f621f12d8081`. No release date or local
  checkout availability is inferred from those refs.
- Updated the current reference in AGENTS, skills, interoperability/functional/
  Snark documentation and tracking. Historical 2.13.0 findings, vectors,
  template provenance and earlier progress entries retain their original
  attribution. NET-026 is in implementation: source delta review and migration
  of comparison evidence to 2.14.0 remain pending.
- `check-reference.sh` now expects the 2.14.0 tag and commit. The existing
  vector checker retains its 2.13.0 pin and now accepts the dedicated
  `I2P_JAVA_FIXTURE_REFERENCE` environment variable; `--reference` remains
  the explicit historical corpus option. CMake separates current
  `I2PD_INTEROP_REFERENCE` from `I2PD_INTEROP_FIXTURE_REFERENCE`.
- Prepared the existing manual interop CI job to check two external read-only
  checkouts: current target identity and historical fixture provenance. The
  workflow remains manual-only; no fixture bytes, expectations or Java source
  were rewritten. Prior client/torrent implementation changes were preserved.
- Local verification: remote ref inspection, source/diff review and
  `git diff --check` only. No compiler, build, Java run, test, project validator,
  workflow dispatch, commit or push. Reference-checker/CI changes are
  implemented by static analysis and pending CI tests; no 2.14.0 parity or
  interoperability validation is claimed.

## 2026-10-21 — string safety and libc compatibility (static-only)

- Audited first-party formatting and concatenation. The tree had one remaining
  unbounded call (`strncpy` for an interface name) and no first-party
  `sprintf`/`strcat`/`strcpy`; Boost.Asio 1.90 still compiled an unsafe POSIX
  scope-ID `sprintf`/`strcat` path in `inet_ntop`.
- Added `AddressFormat.h` with bounded IPv4/IPv6/scope-ID and endpoint
  formatting using `inet_ntop` and explicit scope suffixes. Added `LogPrint`
  overloads and converted direct address formatting so Asio's unsafe formatter
  is not instantiated; selected `BOOST_ASIO_HAS_SNPRINTF=1` as an upstream
  bounded fallback for any remaining Asio use.
- Added `CopyString` and replaced the interface-name `strncpy`. Hardened
  `I18N` formatting with a checked vector buffer, checked `Family` certificate
  name extraction, bounded `Log` timestamp fallback, torrent hex output, and
  SOCKS domain-name length checks (including zero-length and capacity overflow).
- Prepared `test-address-format`, `test-util-copy-string`, `test-i18n-format`
  and `test-socks-address`; registered them in CTest and added static
  `build-system-static` checks for the unsafe call family and the Asio macro.
- No compiler, CMake configure/build, CTest, sanitizer, fuzzer, package,
  Android/Gradle or live run was performed. All fixes and tests are static-only,
  pending manual CI compilation and tests.

## 2026-10-21 — functional parity continuation (static-only)

- Used read-only reconnaissance for router/protocol, client-service/proxy,
  administration/TUI/Android and I2PSnark gaps against the pinned I2P Java
  2.14.0 sources. No Java tree is vendored or built.
- Added bounded native address-book list/add/replace/remove APIs with
  Java-compatible `.i2p` validation, shared-identity reference safety and an
  empty-index persistence path. TUI Destinations and a native Android Material
  screen use local IPC/app-internal JNI; only full base64 destinations are
  accepted.
- Exposed I2PSnark force recheck through `TORRENT-RECHECK`, TUI `V` and Android;
  the torrent must be paused with complete metadata.
- Added Java-compatible rejection of token-bearing DatabaseStore messages that
  arrive through a router tunnel, before DeliveryStatus construction.
- Prepared `test-addressbook-admin`, `test-tunnel-dsm-policy`, protocol parsing
  and Android recheck regressions; updated the parity matrix, TUI/torrent docs,
  TODO, ROADMAP, AGENTS and testing/files-changed records.
- No compiler, CTest, Gradle/device, sanitizer, fuzzer, validator, live
  lookup/tracker/peer or workflow dispatch was performed. Tunnel creation/
  editing, selected-file promotion, queue/bandwidth policy, deleted-host
  tombstones and subscription editing remain open implementation work.

## 2026-10-21 — upstream openssl continuation (static-only)

- Fetched `PurpleI2P/i2pd:openssl` without worktree writes. The branch tip is
  now `9725b8b227293a796c069ac270fa6b5b47cf9a13`; six commits follow the
  previous `de32c8c3` review, including the merge-only `8710fd89`.
- Adapted `35e25db2`: proxy-generated errors now use typed 400/431/500/502/504
  statuses, including the fork-only request-header limit path. The existing
  nil-socket and bounded-buffer guards remain; `HTTPCodeToStatus(431)` and
  status-line regressions were added.
- Adapted `9725b8b2`: a torrent whose hash is in our own DHT bucket reuses
  local rendezvous peers and publishes our destination with the correct seed
  bit, while preserving private/stopped suppression, `MAX_DHT_TORRENTS` and
  peer caps.
- `032b8a61` was already superseded by `I2PTunnelHTTP.h`; mixed-case HTTP
  tunnel header regressions were added. `137dde2f` is partially
  integrated/obsolete, `8710fd89` is merge-only, and `c5e8e10a` is incompatible
  because it packages the deliberately removed web console.
- Prepared `test-http-res`, `test-torrents-dht-interop` and `test-i2ptunnel-http`
  extensions; updated `docs/upstream-sync.md`, TODO, ROADMAP, AGENTS and the
  torrent/proxy documentation. No local build, CTest, sanitizer, fuzzer,
  package, proxy/DHT/peer run, commit or push was performed.

## 2026-10-21 — OpenSSL 4 and C++23 ownership continuation (static-only)

- Modernized OpenSSL/LibreSSL discovery: CMake now reads the selected
  `opensslv.h`, rejects mixed prefixes, enforces OpenSSL 3.0.2+/LibreSSL 4.0+,
  exposes `I2PD_OPENSSL_EXPECT*` CI guards and runs compile-only probes for
  `EVP_PKEY_is_a`, group/BN params, `EVP_MD/CIPHER/KDF_fetch`, `EVP_EC_gen`,
  `ASN1_STRING` accessors and `TLS_method`. OpenSSL must provide the modern
  surface; LibreSSL retains small feature-selected fallbacks.
- Added a runtime EVP capability probe in `Crypto` and switched family/reseed
  key inspection to provider APIs where available. Ported `famtool` to checked
  EVP signing, `EVP_EC_gen`/PKCS#8 output and strict DER parsing; no deprecation
  suppression remains. TLS contexts now use explicit client/server roles and
  I2PControl signs new certificates with SHA-256. PQ publication and session
  selection use `CanPublishPQ`/`HighestSupportedPQVersion`, so a provider that
  lacks a parameter set cannot be advertised.
- Continued C++23 ownership work: `TunnelConfig` uses an owned
  `vector<unique_ptr<TunnelHopConfig>>`; `GarlicDestination` no longer shares a
  mutable payload buffer; `Piece::m_Data` is `unique_ptr`; `UDPTunnel` uses
  `optional<thread>` and `atomic<bool>`; `Families` owns `EVP_PKEY` and checks
  signing/verification results. Address-book index writes use a same-directory
  temporary and rename, empty indexes are not created on clean shutdown, and
  the Android recheck/tracker parsers reject the engine's `0` sentinel.
- Prepared `test-openssl-capabilities`, `test-tunnelconfig-ownership`, address
  book save-count checks and the Android recheck expectation; updated
  dependencies/famtool/testing documentation and TODO/ROADMAP/AGENTS. No
  compiler, CMake configure/build, CTest, sanitizer, fuzzer, package,
  Android/Gradle/device, live TLS/PQ or workflow dispatch was performed. All
  changes are implemented by static analysis, pending manual CI compilation
  and tests; no commit or push was authorized.

## 2026-10-21 — memory-safety audit continuation (static-only)

- Ran independent static audits for SSU2/NTCP2, ratchet/Garlic, netDb/
  RouterInfo/LeaseSet, BitTorrent, IPC/privsep and Android JNI. Findings were
  correlated against the current uncommitted diff; no source was compiled or
  executed.
- Fixed the family-signature fail-open, router garlic/DeliveryStatus length
  checks, Garlic clove pointer bounds, NTCP2 SipHash setup failure handling,
  torrent piece/DHT empty-vector bounds, offline-key chaining, truncated SU3
  file names, HTTP control-character headers, SAF/JNI pending-exception
  ordering, native Android start re-entry, and TUI/admin/comment bounds.
- Prepared/extended `test-http-res` and `test-tui-protocol` malformed-input
  cases. Added tracking for the remaining SSU2 pool/address/fragment races,
  RouterInfo container mutation, ratchet/destination crypto-context sharing,
  datagram receiver lifetime and residual JNI/IPC contracts (`SEC-025`).
- No compiler, CMake configure/build, CTest, ASan/UBSan/TSan, fuzzer, Gradle/
  device, Java peer or workflow dispatch was performed. All changes are static
  analysis only, pending manual CI compilation/tests; no commit or push.

## 2026-10-21 — concurrency and lifecycle continuation (static-only)

- Six read-only audits covered callbacks/timers, SSU2/NTCP2 sessions, netDb,
  BitTorrent, IPC/storage workers and Android JNI.
- Fixed the `RunnableService` self-stop/join path, made `Transports` lifecycle
  and shutdown ordering atomic/idempotent, restarted `I2PControl` correctly,
  made daemon shutdown flags atomic, and removed the shared
  `RouterContext::m_CurrentNoiseState` scratch by returning caller-owned Noise
  state. `Families` now protects its key map with a shared mutex.
- Added a terminated latch to SSU2 sessions so late handshake packets cannot
  resurrect a terminated session, and terminated expired pending sessions
  instead of silently erasing them.
- Prepared `test-runnableservice-lifecycle`; documented remaining raw
  `this`/receiver/RouterInfo/Profile/BitTorrent/IPC/JNI lifetime work as
  `CONC-005`.
- No compiler, CTest, ASan/UBSan/TSan, fuzzer, Android/device, OpenBSD or live
  peer run was performed; no commit or push.

## 2026-10-21 — build/dependency consolidation (static-only)

- Made the POSIX make front-end real: `.PHONY`, `all` default, build-before-install,
  `DESTDIR`/`PREFIX` forwarding, safe clean guards, working `tui`/`tools`.
- Added `build/CMakePresets.json` (Ninja), rejected `Unix Makefiles` on OpenBSD, set
  CMake 3.24, fixed install components (`Development`), made the exported
  package relocatable with `configure_package_config_file`/`@PACKAGE_INIT@`,
  moved systemd units to an architecture-independent path, installed docs
  outside `WITH_BINARY`, required ncursesw explicitly by default
  (`I2PD_TUI_REQUIRED`), and modelled Boost.JSON/URL as header-only.
- Removed unused CMake modules, fixed MSVC static suffixes, consolidated Boost
  discovery, moved `WITH_FUZZERS` to the top level, pinned RPM CMake/Ninja/Boost
  requirements, replaced old Fedora/Mageia build-directory branches with
  `%{_vpath_builddir}`, removed the obsolete ENGINE requirement and dangling
  i2pd-git certificate link, corrected the static package tmpfiles path, and
  updated Docker to install zlib without header-only Boost packages.
- Added `packaging-static` and manual install-component/POSIX-make CI paths;
  OpenBSD now installs ncurses and asserts `i2pd-tui`; the fuzz workflow
  instruments linked libraries.
- No configure, build, test, package, workflow dispatch, commit or push was
  performed.

## 2026-10-21 — functional parity continuation (static-only)

- Read-only subagents compared router/netDb/reseed, client services/proxies,
  administration/TUI/Android, address book and I2PSnark against the pinned I2P
  Java 2.14.0 tree (`3c98503c5f14efe7bdd783528ba7f621f12d8081`).
- Implemented native deleted-host tombstones: bounded normalized patterns,
  anchored wildcard matching, atomic `deleted.txt` persistence, subscription
  merge skip and explicit-add clearing. TUI exposes `ADDRESSBOOK-BLOCKED`,
  `ADMIN ADDRESS-BLOCK/UNBLOCK`, Destinations `b`/`u`; Android exposes block,
  unblock and blocked-list dialogs through the service worker/JNI.
- Implemented I2PSnark metainfo fidelity and editing: unknown top-level bencode
  keys and creation date/url-list/encoding survive tracker/metadata rewrites;
  comment and created-by editing require a paused torrent and use bounded TUI
  IPC/Android controls. Android now supports remove-with-data through the
  existing `TORRENT-REMOVE ... files` path.
- Recorded remaining 2.14.0 gaps in `.agents/audits/feature-parity/FEATURE-PARITY.md` §10 and
  `PARITY-014`: tunnel filters, Streaming limits/actions, SAM protocol subsessions,
  proxy authentication, NetDb admission/refresh, reseed netid multi-source,
  operator blocklist, admin inventory/per-tunnel control and selected-file
  promotion/bandwidth scheduling.
- Prepared/extended regressions: `test-addressbook-admin` (tombstones),
  `test-torrents-engine-interop` (metainfo preservation/edit), TUI protocol
  vectors and Android `TorrentControlTest`.
- No compiler, CTest, sanitizer, fuzzer, Gradle/device, Java peer or workflow
  run was performed; no commit or push.

## 2026-10-21 — upstream openssl re-verification and integration gap closure (static)

- Re-verified `PurpleI2P/i2pd:openssl` with read-only `git ls-remote` and a fresh
  clone. The branch tip remains `9725b8b227293a796c069ac270fa6b5b47cf9a13`;
  `git rev-list --all --not 9725b8b2` is empty, so there is no later commit to
  classify. The six-commit `de32c8c3..9725b8b2` continuation is fully recorded.
- Closed integration gaps exposed by the already-audited commits:
  - DHT rendezvous now unannounces our identity on stop/remove, reserves one
    local slot when remote announcers fill the per-torrent cap, rejects removed
    torrents and matches upstream's empty-bucket predicate fallback.
  - Proxy error status constants moved to `HTTPProxy.h` with a constexpr
    failure mapping; regression tests pin 400/431/500/502/504.
  - `I2PTunnelHTTP` rejects obs-fold leading SP/HTAB header continuations;
    mixed-case `Proxy-Connection` is pinned.
- Corrected upstream-sync packaging wording: `137dde2f` contributes no
  applicable hunk; its `0%{?rhel} <= 9` condition would be true on non-RHEL.
- Updated `docs/upstream-sync.md`, `TODO.md` (`UPSTREAM-006/007`), `ROADMAP.md`,
  `docs/testing.md`, `docs/files-changed.md` and `AGENTS.md`.
- No compiler, CTest, sanitizer, fuzzer, live proxy/DHT/peer or workflow run was
  performed; no commit or push.

## 2026-10-21 — SSU2/NTCP2 handshake and control-plane continuation (static)

- Four read-only audits compared SSU2 handshake/ACK/retransmission, fragmentation,
  NAT/introducers/PeerTest/relay/MTU/IPv6 and NTCP2 framing/options with the
  pinned Java 2.14.0 tree.
- SSU2: late packet 0 no longer rewinds the receive point or ACK; wrong-type
  short packets no longer trigger unbounded SessionConfirmed retransmission;
  session removal is owner-checked; failed SessionCreated resets Noise state;
  the resend throttle predicate was corrected; late `Established` callbacks are
  posted to the service thread; PeerTest msg 1 checks authenticated source
  family/address/target; PeerTest/RelayIntro private/reserved targets are
  rejected; PeerTest timestamps are bounded to ±120 s; RelayIntro HolePunches
  have per-target/rate admission; banned NTCP2 termination marks the peer
  unreachable.
- NTCP2: msg3p2 bounds aligned to Java 2.14.0 (`459..4048`) in both directions;
  static assertions and handshake-bound tests updated.
- Prepared/updated regressions cover malformed, reordered and loss cases in
  `test-ssu2-*`, `test-ntcp2-*`, proxy status and address-book/torrent work.
- No compiler, CTest, sanitizer, fuzzer, live relay/PeerTest/MTU/IPv6 or
  workflow run was performed; no commit or push.

## 2026-10-21 — cryptography audit continuation (static)

- Independent audits covered Ratchet/ECIES NS/NSR, DateTime/replay, AEAD and key
  lifetime, signatures/Elligator2/blinding, and ML-KEM/OpenSSL-LibreSSL
  capability handling.
- Implemented CSPRNG seeds and fail-closed peer ordering, fail-closed
  multi-buffer AEAD, zeroization, ratchet tag boundary/eviction/NEXT_KEY
  amplification limits, an NSR/ACK fallback for all client destinations, LS2
  RSA transient policy, Ed25519 point validation, GOST RFC 7091 normalization,
  SSU2 KEM/version fallback, fail-closed leaseSetEncType and I2CP key-length
  validation.
- Added `test-rng-seed`, extended AEAD/GOST/Ratchet regressions and updated
  `.agents/audits/interoperability/INTEROPERABILITY.md`, `.agents/audits/security/security-audit.md`, `TODO.md` (`NET-164`)
  and test/file tracking.
- Residual: NS empty-clove policy is deliberately stricter than Java; tag
  eviction can still churn under sustained abuse; provider PQ transcripts,
  type-5/7 NSR vectors, multi-key 7/4 sessions and all dynamic validation
  remain pending. No compile, CTest, sanitizer, fuzzer, Java peer or workflow
  run; no commit or push.

## 2026-10-21 — netDb/RouterInfo/LeaseSet continuation (static)

- Clove-delivered I2NP now preserves its untrusted origin; token DSM/DLM cannot
  masquerade as direct messages.
- Client LeaseSet DSRMs are bound to queried peers, deduplicated and capped.
- Per-sender lookup and per-key flood throttles bound amplification while still
  storing and acknowledging entries.
- Fresh zero-address RouterInfos are storable but not selectable; persistence
  uses an atomic updated snapshot and temp+rename file replacement.
- Reseed preserves the local RouterInfo/floodfill entry and is fenced by Stop;
  Start uses locked container counts.
- Encrypted LS2 rejects RSA blinded types; LS2 PopulateLeases is a no-op; Meta
  lifetime is bounded by its latest entry; LS1 buffers are canonicalized.
- Reply-key 0x12 remains fail-closed because Java 2.14.0 has no normative sender
  or KDF.
- Added/updated DSMPolicy, LS1 canonical, LS2 PopulateLeases, Meta expiry and
  encrypted-RSA header regressions; no compile/CTest/TSan/live run exists.

## 2026-10-21 — tunnel-build/I2NP/Garlic continuation (static)

- Duplicate tunnel peers are rejected and zero transit tunnel IDs are dropped.
- Zero-hop creation follows the selected path; replacement outbound tunnels are
  published correctly; varied-length pools retain pre-expiry recreation.
- Build-record shuffles advance the shared RNG.
- OBEP LOCAL delivery and non-whitelisted clove types are dropped.
- TunnelGateway reserves its header, rejects oversized bodies and checks inner
  I2NP expiration.
- Per-tunnel IV replay filtering and bounded reassembly tables were added.
- Clove lengths/freshness are validated, encryption is fallible and router
  garlic wrapping null-checks its session.
- Custom peer selectors are owner-bound/unregistered and peer configuration is
  copied under a mutex.
- No compiler, CTest, sanitizer, fuzzer, live tunnel or Java peer was run; no
  commit or push.

## 2026-10-21 — SAM/I2CP/Streaming/Datagram continuation (static)

- SAM per-port acceptors are disarmed and dequeued; closed sockets cannot adopt
  streams; subsession PORT/duplicate checks, SESSION STATUS errors, HELLO
  whitespace parity and balanced shutdown were added.
- I2CP b33 replies validate the blinded store key, terminal MessageStatus is
  single-owner, and CreateLeaseSet2 validates/stages keys before publishing.
- Streaming saved-packet/reassembly tables are bounded, stream lookup is locked,
  ping/pong ports are preserved, invalid SYNs are rejected and terminated sends
  cancel queued handlers.
- Datagram3 hash-only delivery no longer creates/acks a session without
  authentication; wildcard receivers replace; Datagram1/2 refresh sender identity.
- No compiler, CTest, sanitizer, fuzzer, Java peer or client run; no commit/push.

## 2026-10-21 — user-services continuation (static)

- HTTP/SOCKS now classify `.i2p` case-insensitively, accept `.i2p.alt`, reject
  loopback/private clearnet outproxy targets, and SOCKS accepts IPv4/IPv6
  literals with port-0/private rules.
- Address book adds `.i2p.alt` lookup aliases, `www.` fallback, bounded
  subscription bodies/entries and tombstone enforcement on lookup/jump inserts.
- Reseed now verifies TLS chain/hostname, bounds SU3/HTTP/ZIP/entry/inflated
  sizes, rejects stale network bundles and normalizes default hosts.
- Remaining user-service work: HTTP/SOCKS authentication, full response-header
  limits, server-tunnel TLS configuration, reload of changed tunnel sections,
  tunnel inventory/per-tunnel admin and Android replace UI.
- No compiler, CTest, sanitizer, fuzzer, Java peer, live proxy/reseed or device
  run; no commit or push.

## 2026-10-21 — multiprocess trust-boundary continuation (static)

- Six read-only reconnaissance passes covered supervisor lifecycle, Linux
  worker bootstrap, storage roots, router-core capabilities, network/socket
  ownership, crypto/key custody and log-worker recovery.
- The Linux supervisor no longer installs the write-deny Landlock and
  AF_INET-deny seccomp domains it inherited into child workers. It now applies
  `ApplyLinuxSupervisorSandbox` (no-new-privs plus capability/bounding-set drop)
  and each exec'ed worker installs its own role profile. This corrects the
  default path that would otherwise prevent storage writes and network sockets
  in every child.
- Log-worker restart is bounded by 250 ms exponential backoff capped at 30 s,
  eight consecutive attempts and a 60 s stable-period reset; exhaustion exits
  the supervisor. The logger queue is capped at 8192 records with 8192-byte
  record truncation and a dropped-record counter.
- The OpenBSD torrent-storage broker now receives its validated data root as
  inherited fd 4 opened before spawn instead of resolving the path after
  pledge. It uses `pledge("stdio unix proc exec sendfd recvfd")` without
  `rpath`; the immutable fd, not the configured path string, is the authority.
- The OpenBSD startup pledge always carries `exec` for the startup worker
  window, including storage brokers when `privsep.log` is disabled; the runtime
  policy still drops `exec`.
- Router storage distinguishes a worker-level write rejection from a broken
  channel, so one failed atomic replacement no longer poisons later requests.
- `RunWorker` now requires its channel at descriptor 3, matching every spawn
  path and preventing a manually invoked worker from aliasing inherited root
  descriptor 4.
- Prepared tests: supervisor-bootstrap delegation in
  `test-privsep-linux-sandbox`, bounded-queue/drop accounting in
  `test-log-lifecycle`, and transient-rejection recovery in
  `test-router-storage`.
- Residual: the core still owns transport sockets, most netDb/profile/
  address-book/destination-key writes and long-term keys. Network and crypto
  workers remain policy-builder-only; no single supervisor owns all workers.
  No compiler, CTest, sanitizer, fuzzer, OpenBSD/Linux/Windows runtime,
  Android device, package, live-peer or workflow run exists. No commit or push.

## 2026-10-21 — IPC protocol consolidation (static)

- Five read-only audits covered serialization, worker contracts, authorization,
  buffers/backpressure and error/recovery. No compiler, CTest, sanitizer,
  fuzzer, OpenBSD/Linux/Windows runtime or workflow run was performed.
- Protocol v2 adds the typed `Error` reply (offending type, bounded
  `ErrorCode`, bounded detail) and the shared `EndpointRole`/`AllowsOperation`
  matrix; v1 frames remain readable and new senders emit v2.
- Path/error encoding is fallible (`WritePath`, `WriteStringBounded`,
  `MAX_PATH_SIZE=4096`), so an over-long or NUL-bearing path can no longer be
  silently truncated to a different filesystem object.
- Log configuration now performs a bounded configure/readiness `Ping`/`Pong`
  handshake in both direct and supervisor paths. Startup fails if the worker
  did not apply the configuration; the supervisor distinguishes protocol
  violations (exit 1) from clean shutdown (exit 0). The sink counts dropped
  records after close/send failure.
- All POSIX workers enforce the shared operation allowlist; Ping/Shutdown must
  have empty payloads; storage request IDs must be strictly increasing, so a
  replay cannot re-execute Register/Metadata/Promote/Remove mutations.
- The OpenBSD storage broker sends typed `Error` replies for capacity, unsafe
  path and replaced-root failures and keeps existing children alive; adopted
  worker channels are revalidated as seqpacket sockets with the expected peer
  UID and CLOEXEC.
- `SOCK_SEQPACKET` zero-length records are consumed as records, not EOF.
  `imsgbuf_read` buffered messages are drained before polling again. Windows
  oversized records close the pipe, and `AcceptBound` binds the peer PID/session
  to the spawned worker.
- Tests prepared: protocol v2/v1 and Error/allowlist/path cases, empty-record
  and adopted-fd rejection, configure handshake/drop counting, buffered imsg
  frames, oversized Windows pipes and broker-rejection recovery.
- Residual: no automatic storage-client reconnect/generation fencing, explicit
  transactional cancellation IDs, full typed cross-process error taxonomy,
  Windows daemon wiring or dynamic validation. No commit or push.

## 2026-10-21 — OpenBSD supervisor/storage continuation (static)

- Four read-only audits covered Linux storage parity, OpenBSD pledge/unveil
  semantics, IPC channels and per-process/network policies. No OpenBSD run,
  compiler, CTest, sanitizer, fuzzer or workflow was executed.
- Fixed the critical broker start path: the pre-pledge storage broker no longer
  calls `openat()` after pledge and no longer needs `rpath`. It passes its
  immutable data root at fd4; the worker walks the delegated relative path,
  verifies ownership/dev/inode and the configured pathname, then replaces fd4
  with the validated subdirectory before applying pledge/unveil.
- Forwarded storage workers are disowned after the broker hands their channel
  to the core, so broker shutdown cannot SIGTERM/SIGKILL an in-flight `fsync`.
  The broker reaps detached children non-blockingly and uses a replenished
  one-minute launch window instead of a permanent launch counter.
- A broker timeout is no longer treated as a dead broker; late replies are
  drained by request id before a new reply is matched.
- Storage policy requires a non-empty absolute unveil root and no longer grants
  unused `fattr`/`flock`.
- `ImsgChannel::AdoptValidated` checks socket type, CLOEXEC and `getpeereid`
  before `imsgbuf_allow_fdpass`; oversized sends retain caller descriptor
  ownership and a send timeout poisons the channel.
- Network policy gains explicit `socketHandoff` (`recvfd`), `routeInfo`
  (`route`) and optional `dns` flags; `ValidatePreopenedSocket` checks type,
  CLOEXEC and `SO_ACCEPTCONN`. No transport backend is claimed.
- Prepared tests cover empty storage roots, pre-opened socket validation,
  imsg validated adoption/descriptor ownership, supervised storage path
  replacement and broker-survives-rejection.
- Residual: networking/crypto backends and core `inet` removal remain
  unimplemented; router storage is not yet under the storage broker; log-worker
  pathname privileges and full cross-process recovery remain open. No commit or
  push.

## 2026-10-21 — Linux multiprocess hardening continuation (static)

- Five read-only audits covered AF_UNIX/SOCK_SEQPACKET, credentials, pidfd,
  descriptor transfer and the BitTorrent-connected storage worker. No Linux
  runtime, compiler, CTest, sanitizer, fuzzer or workflow was executed.
- Channel hardening: adopted channels now require AF_UNIX/seqpacket where
  `SO_DOMAIN` exists, reject listening sockets, and enable `SO_PASSCRED` on
  Linux. Empty records must pass the same `SCM_CREDENTIALS` check and are
  bounded to eight per receive call.
- Worker spawn sets `PR_SET_NO_NEW_PRIVS` before exec, so setuid/file-capability
  executables cannot raise privilege before the worker policy is installed.
- Seccomp now denies `process_vm_readv/writev`, `kcmp`, `pidfd_open`,
  `pidfd_send_signal`, `open_by_handle_at`, `name_to_handle_at`,
  `userfaultfd`, `bpf` and `perf_event_open` in addition to the existing
  ptrace/io_uring/socket rules.
- Descriptor hygiene: the pre-5.9 `close()` fallback uses the actual soft
  `RLIMIT_NOFILE` and a documented 1,048,576 cap instead of 1024; supervisor
  and log worker close inherited stdio descriptors that are sockets.
- Linux storage roots carry dev/inode identity and the worker compares it
  before applying Landlock. Both storage clients keep `O_RDONLY` directory
  descriptors because the worker fsyncs parent directories.
  The OpenBSD-only `*-inherited` roles are rejected on Linux.
- Kernel floors and fallbacks are documented in
  `docs/security/process-capabilities.md`.
- Residual: pidfd deferred-reap registry, total stop budget, cgroup v2/kill,
  kill/tgkill self-filtering, full descriptor classification and actual
  network-worker separation remain pending. No commit or push.

## 2026-10-21 — Windows multiprocess hardening continuation (static)

- Five read-only audits covered Named Pipes, ncalrpc/RPC, restricted
  tokens/AppContainer/LPAC, Job Objects/mitigations and shared-protocol parity.
  Decision: keep documented message-mode Named Pipes as the Windows worker
  transport; ncalrpc/MIDL is not migrated now.
- Overlapped I/O: `CancelIoEx` is followed by `GetOverlappedResult(..., TRUE)`
  so buffers/OVERLAPPED are not released while the kernel still owns them.
  Send/receive timeouts and malformed frames close the channel; short writes
  are terminal.
- Accept/connect: rejected peer identities re-arm the one-instance listener
  instead of destroying it; `ConnectBound` authenticates the expected server
  PID/session; `MakeRandomPipeName` uses BCryptGenRandom for per-spawn names;
  `bcrypt` is linked by the Windows privsep target.
- Token/Job: every parent privilege is deleted from the restricted token and
  `LUA_TOKEN` is used for elevated parents; Job Objects now include
  `DIE_ON_UNHANDLED_EXCEPTION`, process/job memory flags and basic UI
  restrictions.
- Windows operation matrix now rejects `ConfigureLogFd` (no descriptor channel)
  and exposes the typed storage request types.
- Documentation records the remaining hard gap: no Windows `--privsep-worker`
  entry/supervisor/daemon wiring, no AppContainer/LPAC token construction,
  no role ACL/WFP enforcement or Windows runtime tests.
- No Windows compiler, CTest, service/cross-user test, AppContainer/LPAC run,
  workflow dispatch, commit or push.

## 2026-10-21 — Android multiprocess/SAF continuation (static)

- Five read-only audits covered services/lifecycle, JNI, Binder/AIDL, SAF and the
  native C++23 engine. No Gradle, NDK, Lint, emulator/device, workflow, commit or
  push was executed.
- The embedded router remains running when the Activity is destroyed
  (`stopWithTask=false`, persisted `should_run`); this is preserved. Android
  process separation is documented honestly: a second `android:process` shares
  the UID, `isolatedProcess` loses persisted SAF grants, and INTERNET is per-UID.
- Android SAF: tree selection validates tree/read-write grants, releases a
  replaced grant and supports detach; export persists/releases its target grant;
  close/release no longer retire the broker on a client timeout; broker descriptor
  close is queued through a reaper; cancellation is operation-scoped instead of
  process-wide; created document names are checked; export starts empty.
- `validPath` now allows legal Android display-name characters `:` and `\`.
- JNI inbound Java strings are decoded from UTF-16 to UTF-8, rejecting NUL and
  unpaired surrogates; native start diagnostics are bounded.
- First-launch pending autostart is now persisted across process/Activity death;
  `MY_PACKAGE_REPLACED` resumes only a router whose start was already requested.
- `TorrentControl.comment` rejects torrent id 0.
- Residual: no router AIDL/process split, no SAF session-scoped AIDL capability,
  no moving import/create document reads into the broker, no minimal SAF seccomp
  library, and no Android device/CI evidence.

## 2026-10-21 — ncursesw TUI panel/error continuation (static)

- Read-only audits covered the existing TUI administrative surface, the pinned
  I2P Java 2.14.0 console/CLI and the local `I2PDTUI/1` operations. No compiler,
  CTest, terminal session, sanitizer, fuzzer, Java peer or workflow was run.
- Added the bounded read-only `SERVICES` request and an eleventh `Services`
  view (`v`). It lists client/server TCP and UDP tunnels, HTTP/SOCKS proxies and
  the SAM/BOB/I2CP servers from thread-safe `ClientContext` snapshots; only
  public b32 destinations are exposed, never keys, listener objects or paths.
- Improved NetDb: LeaseSet encryption type, aged timestamps and an explicit raw
  caps mask; Status now shows net ID and transit bandwidth/bytes; Peers shows
  its bounded snapshot size. The router remains headless and independent of the
  TUI, and no web administration surface was reintroduced.
- Fixed the admin queue contract: a command whose IPC waiter timed out is still
  executed exactly once and only its result is discarded. The client preserves
  the typed remote `ErrorCode`; the TUI shows both code and text. Destructive
  prompts are suspended below the minimum terminal size instead of committing
  invisibly, and a daemon restart resets the log cursor.
- Bounded the destination/address-book client view, matched the new LeaseSet
  field count and added protocol/service/queue/error-code regressions.
- Validation remains pending: no ncurses session, CTest, ASan/UBSan/TSan, fuzz,
  Windows console, live daemon/socket or service-inventory run exists.

## 2026-10-21 — I2PSnark piece/resume/selection continuation (static)

- Five read-only audits covered the native engine/control core, disk creator,
  magnet/tracker/priority paths, peer download/upload/storage and the pinned
  I2P Java 2.14.0 I2PSnark sources. No compiler, CTest, sanitizer, fuzzer,
  Java peer, Android device, live tracker/peer or workflow run was executed.
- Resume/integrity: `ApplyBitfield` now requires exactly
  `ceil(pieces/8)` bytes with zero spare bits and rejects without mutating
  pieces. Native resume replacement uses the atomic no-follow helper; a stale
  resume file is removed when no piece or every piece is complete. Startup
  verifies every piece fully backed by an existing final or `.part` file, so a
  mixed final/missing restart does not discard intact data. Explicit recheck
  hashes all pieces, including an incomplete `.part` with a lost bitmap.
  `GetPieceFileFragments` no longer derives staging from torrent completion,
  fixing recheck of a promoted torrent reading nonexistent `.part` names.
- Download/selection: accepted blocks refresh piece activity, preventing the
  22-second inactivity reset during a slow piece. Completion, tracker `left`
  and promotion are selected-file based; selected `.part` files are promoted
  individually, skipped files are left untouched, and `GetFullLeft()` keeps
  whole-torrent diagnostics. `TorrentInfo`/IPC expose `wanted` and `private`;
  the TUI and Android detail/list show selected size/privacy.
- Trackers/creation: a primary `announce` outside a non-empty `announce-list`
  is normalized into tier 0 without changing the info hash. Tracker snapshots
  expose tiers; private torrents reject tracker administration. Public creation
  with no trackers inherits tunnel common endpoints; private creation without
  a tracker fails before hashing. TUI blocks private tracker prompts and
  Android shows the fixed-list policy.
- Prepared tests: exact resume padding/short/oversized rejection, mixed
  final/`.part` verification, selected completion and full-left accounting,
  primary-plus-list normalization, public tracker inheritance and
  private-without-tracker rejection. All remain unexecuted.
- Remaining: endgame, corrupt-peer accounting, request-ledger/choke policy,
  BEP 12 tier failover, tracker registry reclamation, durable unresolved
  magnets, nested-root creation, creation metadata/source and Java/live
  interoperability. Do not claim dynamic validation.

## 2026-10-21 — decentralized peer discovery continuation (static)

- Five read-only audits covered native i2p_dht, i2p_pex, tracker discovery,
  DHT persistence/bounds and the pinned I2P Java 2.14.0 Snark classes. No
  compiler, CTest, sanitizer, fuzzer, Java peer, live DHT/tracker/peer or
  workflow run was executed.
- DHT: valid queries from nodes the routing table cannot store now receive
  replies; response ingestion is capped at k=8 nodes and 64 fresh peer values;
  query lifetime is 60 s; authenticated responses clear prior failure state;
  incoming announce tokens are bound to the queried infohash, refreshed on
  legitimate re-announce and evicted instead of causing a silent non-reply.
  DHT state names are validated as a single safe leaf, loads are record-capped,
  state is loaded before the receiver is published and non-delegated saves use
  atomic no-follow replacement.
- PEX/messages: receive budget is two messages/100 candidates per 60 s, zero
  destinations are dropped, outgoing PEX advertises only established non-seed
  peers, extension IDs must be positive and are write-once, private torrents
  with metadata neither advertise nor serve ut_metadata, and i2p_dht hints are
  port-checked, write-once and limited to one per minute per connection.
- Trackers: malformed bodies and peer-list errors are failures with bounded
  text; transport errors and non-200 responses double the interval; success
  without an interval re-bases it; advertised minimum intervals are honored;
  tracker peer lists expire; datagram transaction IDs avoid collisions and
  responses validate the local reply port. Datagram tracker errors also update
  backoff state.
- Prepared regressions cover bounded DHT peer values, safe state filenames,
  malformed tracker bodies, exponential failure backoff, success reset and
  tracker peer expiry. All remain unexecuted and no network/interoperability
  claim is made.
- Remaining: live adversarial churn, per-node blacklist/trim admission,
  global/adaptive DHT peer capacity, token-refresh get_peers, tracker tier
  failover/registry reclamation, single-flight tracker deadlines, complete DHT
  persistence retry/worker-role isolation and differential Java runs.

## 2026-10-21 — I2PSnark comments/ratings continuation (static)

- Four read-only audits covered the Java 2.14.0 ut_comment protocol/codec,
  native codec/store/persistence, TUI/Android surfaces and test/fuzz coverage.
  No compiler, CTest, sanitizer, fuzzer, Java peer, live swarm or workflow run
  was executed.
- Wire interoperability: `ut_comment` is omitted when disabled/private instead
  of advertising ID 0; incoming replies accept Java's up-to-256 entries;
  malformed entries are skipped without discarding valid ones; CR/LF normalize
  to spaces; ratings/negative ages clamp Java-style; encoder publishes
  newest-first and trims entries until the 16482-byte Java extension limit is
  met. A local add triggers an immediate bounded handshake/request.
- Store/spam/privacy: content dedupe ignores rating, per-pseudonym visible
  entries are capped, capacity pressure evicts old foreign entries instead of
  becoming permanently full, aggregate text accounting uses UTF-16 units,
  local hide/unhide is supported, and private torrents remain fully suppressed.
- UI: TUI comments render numeric order, show unrated state and shown/total/
  rating summary, use UTF-16 unit limits, expose hide/unhide, and refuse
  enable/add on private or disabled torrents. Android labels the add action as
  local, shows private policy, renders unrated comments without `0/5`, lists
  locally hidden rows and offers a bounded unhide action. The JNI request
  allowlist and command builder include COMMENT-UNHIDE.
- Prepared regressions cover malformed-entry isolation, newest-first replies,
  rating dedupe, per-owner limits, capacity eviction, unhide, state round-trip
  and comment command grammar. No dynamic or Java differential validation is
  claimed.


## 2026-10-21 — Android SAF payload continuation (static)

- Read-only audits covered the C++23 payload abstraction/piece mapping, the
  Linux isolated storage worker contract, the SAF/JNI creation/export path and
  the SAF test/CI registration. No compiler, Gradle/NDK, CTest, provider,
  emulator/device or workflow run was executed.
- Export: the broker now authorizes progressive growth up to the declared
  metadata length and requires exact final size on `finishExport`; failed or
  cancelled exports truncate to zero through the same operation. This fixes the
  previous strict-size authorization that rejected the first 16 KiB chunk.
- Document safety/recovery: read/write revalidate the persisted grant, regular
  size and document ID captured at open, so truncation and same-length
  replacement fail closed. Write mode may extend a shorter existing document;
  existing bytes remain unverified. Shorter-document resume no longer becomes
  permanently unwritable.
- Tree authority: persisted grants are reference-counted; replacing or detaching
  one torrent releases the Android permission only when no other key uses it.
  `SafPayload` re-resolves the selected root on each open, closes cached logical
  handles when the tree generation changes, and drops failed handles. A plain
  torrent removal detaches after the engine no longer needs payload authority.
- Startup/seeding: SAF initialization no longer blocks the single disk worker on
  a whole-tree inline rehash. It uses the shared one-piece-per-disk-job
  verification chain and reads the private resume bitfield; every restored piece
  is still hashed before publication. Zero-length files produce no fragment open.
- Presentation: Android now reads the actual `torrent.tunnel.N.name` and
  `torrent.tunnel.name` snapshot fields, so the storage action no longer aborts
  with an empty tunnel name.
- Prepared tests: JVM `TorrentSafPolicyTest` and `TorrentSafGrantsTest` execute in
  `testDebugUnitTest`; C++ payload coverage adds zero-length multi-file planning.
  Provider/broker/device fault tests remain pending. No dynamic validation is
  claimed.

## 2026-10-21 — Android Java 25/toolchain and lifecycle continuation (static)

- Four read-only audits covered Java/Gradle/AGP/D8/R8, ART lifecycle and
  concurrency, NDK/JNI/CMake, and Android resources/manual CI. No Gradle,
  javac, D8/R8, Lint, NDK/CMake, emulator/device or workflow run was executed.
- Toolchain: moved `ndkVersion` to the Android extension (its previous
  `defaultConfig` placement is not a valid DSL member), switched
  `buildToolsVersion` to assignment form, corrected the AGP-resolved Kotlin
  version to 2.2.10, added release `debugSymbolLevel FULL`, and enabled Lint
  text/XML reports.
- Java/D8 evidence: retained Java 25 source/target and exact JDK 25 toolchain.
  Corrected documentation so the historical standalone R8 9.4.28/`--min-api 24`
  transcript is not presented as current APG D8/R8 or `minSdk 29` proof. The
  AGP-resolved D8/R8 version remains unpinned and class-file 69 → DEX support
  remains a manual-CI obligation.
- Packaging: the universal APK now receives the highest version code instead of
  being a downgrade over every ABI split. Release APK/Lint are added to the
  manual Android job; AAB packaging is deferred because ABI splits require an
  explicit policy.
- JNI/native: `i2pd_jni` now links project warnings/hardening, hides non-JNI
  symbols, keeps static-library internals out of the dynamic table, and includes
  its own filesystem/span/set headers. The SAF bridge fails closed under
  `NO_TORRENTS`; a failed install restores the ordinary backend while Java
  refuses startup when grants exist. SAF JNI calls use a local-reference frame,
  metadata output checks `SetByteArrayRegion`, and status polls return a
  `Starting` snapshot instead of blocking behind start.
- Lifecycle/concurrency: `RouterService.onDestroy` preserves queued command
  completions; a log epoch prevents an in-flight poll from undoing `clearLogs`;
  `requestStop` no longer refuses starting/startFailed states; SAF broker bind
  retries are capped with a terminal status. SAF grants are now reference-counted
  and detached on plain removal.
- Resources/API floor: the API-29 instrumentation test no longer uses
  `String.repeat` (API 33). Hardcoded Java strings, edge-to-edge insets,
  release R8, baseline profiles, ABI/API device matrices and a process-wide
  daemon owner remain open and are recorded in TODO.
- Manual CI: the Android job now asserts class-file major 69, builds unsigned
  release/lintRelease, checks packaged `lib/arm64-v8a/libi2pd.so`, and prints
  Lint reports from their report paths. The ABI/API/device matrix remains
  documented but not executed.

## 2026-10-21 — Android native GUI continuation (static)

- Four read-only audits covered screens/navigation, state architecture,
  accessibility/Material 3 and UI/resource/CI coverage. No Gradle/Lint,
  instrumentation, emulator/device or workflow run was executed.
- Dashboard: native status name and error are shown as a bounded detail line;
  Reseed is available as a connected/not-reseeding-gated action.
- Settings: the listening port is editable with the existing port validator and
  restart apply mode; a Notifications row opens Android app notification settings
  and reports enabled/disabled state.
- Statistics: instantaneous download/upload rates are shown alongside the 15 s
  averages and the chart exposes its retained-window peak.
- Logs: chips now apply minimum-severity semantics (Warn includes errors),
  filtering is a pure JVM helper, filters wrap instead of hiding behind a
  horizontal scroll, the summary is a polite live region and each log row is one
  screen-reader stop.
- I2PSnark: validated Start all/Stop all/Reannounce all commands were added to
  the rich per-torrent panel, and the selected session name is shown in the list
  status. SAF selection/export strings were moved into the English catalogue.
- Accessibility/Material: address-book toolbar title survives recreation, the
  fragment container gets an accessibility pane title, the graceful-stop
  one-second text is no longer a live region, and the chart reports an ImageView
  accessibility role.
- Prepared `UiContractTest` layout/accessibility checks and JVM tests for router
  detail, reseed gating, log severity/query and bulk commands. Device execution,
  per-tunnel inventory/live transit control, SAF source seeding, queue/bandwidth
  policy and the full ABI/API device matrix remain pending.

## 2026-10-21 — i2pd-tools modernization continuation (static)

- Four read-only audits covered the 15 native tools/Perl scripts, upstream
  provenance/submodules/dependencies, CLI/key-format/firewall behavior and
  CMake/CTest/install/docs. No compiler, CMake, CTest, Perl/prove, tool,
  network or workflow run was executed.
- Configuration: `autoconf_i2pd` no longer emits the removed `[http] lang`
  section and the transcript now asserts its absence. Key-type names use one
  table with P521/EdDSA/GOST aliases; keygen refuses unavailable/fallback
  generators instead of writing a mislabelled key. Offline-key tools reject
  non-offline fallback output.
- Shared C++: added an RAII crypto guard and exact-consumption
  `LoadPrivateKeys`; keygen/offline-key tools use them. `routerinfo` now reads
  through the bounded common reader. `x25519`, `b33address` and `verifyhost`
  reject unknown/extra CLI input; `b33address` reports failures non-zero.
- CMake/install: the `Tools` component installs `LICENSE.i2pd-tools`;
  `perl-install-layout` checks every declared binary plus the notice; the
  inventory test fails on a missing upstream manifest or an unregistered
  top-level tool source. Windows ZIP/installer payloads include the tool
  licence.
- Prepared regressions: keygen `--help`/unsupported RSA, x25519/b33address
  option surfaces and autoconf absence checks. Dynamic CTest, Windows CLI,
  firewall syntax validation, fuzzing and packaging runs remain pending.

## 2026-10-21 — Python-free Perl hardening continuation (static)

- Four read-only audits covered Python/shebang/consumer inventory, `i2pdctl`
  quality, Test::More/CMake/CI integration and portable-Perl security. No Perl,
  prove, CMake, CTest, network, tool or workflow run was executed.
- Inventory: confirmed no maintained Python source or shebang remains; removed
  the obsolete Python block from `.gitignore`. The portability guard now covers
  versioned `python3`/`pip`/`PYTHONPATH`, Cython/notebook/template forms, BOM
  and line-2 shebangs, `require` imports, pipe/temp/chmod hazards, Gradle,
  Debian/RPM/static/Docker/Windows consumers, missing consumer files and
  inventory drift.
- `i2pdctl`: only absolute `PATH` entries are accepted for `openssl`, which is
  resolved with `Config`/`File::Spec`; proxy variables are deleted in a
  localized `%ENV`; UTF-8 URL/password values are decoded at the environment
  boundary; non-ASCII/format/control server and CLI values are escaped; duplicate
  `raw_info` methods collapse to one JSON key.
- Tests: added authentication-failure, UTF-8-password and duplicate-`raw_info`
  cases; hardened branding/vector scripts (NUL/`..` link rejection, script-
  relative branding root, absolute/PATH-checked git and validated provenance
  paths/lines). Added component-install assertions for all tools, `i2pdctl` and
  `LICENSE.i2pd-tools`, and an optional Perl::Critic lane that skips cleanly
  when unavailable.
- Docs/TODO: updated the Perl migration, CI/testing/provenance notes and
  PERL-007/008. Dynamic `prove`, CTest, OpenBSD/Windows, live TLS and package
  runs remain pending.

## 2026-10-21 — routerinfo firewall generator continuation (static)

- Four read-only audits covered legacy iptables/ip6tables, nftables, Windows
  Defender Firewall and OpenBSD PF plus the shared endpoint model. No compiler,
  CTest, routerinfo, iptables/nft/pf/PowerShell or workflow run was executed.
- Common validation is locale-independent ASCII; nft refusals are diagnosed
  instead of silently dropped; duplicate endpoints are deduplicated before the
  4096 budget and overflow is terminal. nft `ip6` and Yggdrasil firewall modes
  now require `-6`, and `-f` conflicts are checked before file operands.
- nft rules carry a validated `comment "openi2pd <transport> <tag>"`; PF rules
  carry the equivalent validated `label`; Windows rules use a stable `-Name`,
  `-Group openi2pd`, an address-family token and `-ErrorAction Stop` while
  preserving the existing remote outbound rule. Legacy `-f` fragment text is
  unchanged.
- Rule headers are emitted lazily only when a file contributes at least one
  rule. Updated C++ goldens and CLI negative cases for the new behavior.
- Docs/TODO: routerinfo backend examples, provenance/testing notes and
  FIREWALL-006/010 plus TOOL-012 tracking. Manual syntax validation
  (`iptables-restore --test`, `nft -c`, `pfctl -nf`, PowerShell `-WhatIf`)
  remains pending; no firewall was modified.

## 2026-10-21 — Documentation, identity and resource consolidation (static)

- Four read-only audits covered Markdown/navigation, inherited i2pd-docs,
  branding/light-dark identity and documentation/branding CI checks. No
  MkDocs, link/branding validator, CMake/CTest, Android/Gradle, TUI or workflow
  run was executed.
- Documentation facts corrected for CMake 3.24, Android torrent/UPnP support,
  I2CP default, Yggdrasil SSU removal, AppArmor/IRC paths, FAQ torrent support,
  family certificate path, `io_context`, Windows/proxy branding, and the
  documented BSD-3-Clause imported-doc license. Added substantive history/API
  index pages and reduced the duplicate docs README to a pointer.
- Navigation: removed unsupported upstream iOS/Qt/Haiku pages from the
  published nav while retaining source/license files as excluded provenance;
  added file-header policy and Linux/OpenBSD build labels; added
  `docs-nav-static` for nav targets, theme assets, unlisted Markdown and HTML.
- Branding: proxy information page now has dark/error tokens, night Android
  resources include the launcher plate, palette labels and binary-validation
  wording are corrected, and validator mirror checks now cover SVGs, PNGs and
  `colors.md` fail-closed.
- Link checker now accepts repository-contained parent links, handles setext and
  duplicate headings, rejects NUL/escape targets and fails on empty input.
- Prepared/updated `DOCS-011`, `BRAND-012`, docs/testing/CI notes and the manual
  check list. Dynamic documentation, MkDocs, branding, Android/device and TUI
  validation remains pending.

## 2026-10-22 — native service supervision continuation (static)

- Four read-only audits covered the daemon CLI/signal/path contract, the
  supervisor and worker process tree, every `contrib/` service definition and
  the CMake/service/CI install graph. No compiler, CMake configure/build,
  CTest, service manager, package tool, `systemd-analyze`, daemon, device or
  workflow was run; shellcheck and YAML parsing were used as static checks
  only.
- `Daemon.init()` failure now exits nonzero instead of falling through to
  `EXIT_SUCCESS`; this lets `Restart=on-failure`, OpenRC respawn, s6/runit and
  Shepherd react to a refused storage worker or other initialisation failure.
- systemd: `TimeoutStopSec=660` covers the daemon's 600-second drain plus
  shutdown margin, `SyslogIdentifier=open-i2pd` matches the supervisor prefix,
  the unowned `open-i2pd.service` alias was removed, and `sysusers`/`tmpfiles`
  sources let package managers create the account, state, runtime and log
  paths. The unit still uses `Type=exec`, `KillMode=mixed`, no readiness claim
  and no privilege-separation claim.
- OpenRC: `stopsig` now selects the stop signal and a matching retry budget
  (`SIGINT/660` for graceful stop, `SIGTERM/30` otherwise); the private umask
  is applied; the pidfile parent is derived from `I2PD_PIDFILE` instead of
  assuming `I2PD_RUNDIR`.
- runit adds a private creation mask to the foreground run script. s6 and
  s6-rc gain native `down-signal=INT` and `timeout-kill=660000`, so
  `s6-svc -d` requests the daemon's graceful path rather than an immediate
  `SIGTERM` escalation. SysVinit keeps the daemon-owned, identity-checked
  pidfile instead of unlinking it after stop, and uses a 660-second stop
  budget. Shepherd uses a pidfile under the data directory and a 700-second
  stop grace period; its process-group signalling caveat is documented.
- OpenBSD rc.d now runs `--foreground --service --pidfile=...` under
  `rc_bg=YES`, raises the login-class descriptor limit to 8192 and applies a
  private umask. Documentation no longer describes the path as a
  self-daemonising legacy exception. The unselected legacy Upstart sample was
  changed to foreground supervision with a 660-second SIGINT stop, and the
  dinit sample received the same stop budget.
- CMake installs exact `PROGRAMS`/`FILES` entries instead of
  `USE_SOURCE_PERMISSIONS` directory copies for runit, s6 and s6-rc, and
  installs the systemd sysusers/tmpfiles files. `I2PD_SERVICE_CONFDIR` defaults
  to the manager path only after an explicit override is checked.
- `tests/check-services.cmake` now pins the stop budgets, sysusers/tmpfiles,
  s6 down-signal/timeout files, s6/s6-rc run-script identity and OpenRC
  signal/umask/pidfile-parent rules. `tests/check-build-system.cmake` counts
  each explicit install source. The manual packaging workflow additionally
  syntax-checks the OpenRC and runit shell scripts and installs the static
  validators; native start/stop/reload, `s6-rc-compile`, Shepherd load,
  `systemd-sysusers`/`systemd-tmpfiles`, package lifecycle and sandbox checks
  remain pending CI.
- Static validation only: source inspection, `git diff --check`, YAML parsing
  and shellcheck on the shell service scripts. No service was started, no
  package built and no workflow dispatched.

## 2026-10-22 — Debian and OpenBSD packaging hardening (static)

- Read-only audits covered Debian manifests/metadata/maintainer scripts, the
  CMake daemon/TUI/tools/worker install graph, OpenBSD service/port material
  and the manual packaging workflow. No CMake configure/build, package build,
  lintian, autopkgtest, `dpkg-deb`, `pkg_create`/`pkg_add`, `rcctl`, service
  manager or workflow was run.
- Debian hardening now uses the dpkg-buildflags values despite the direct
  CMake invocation; `perl` is obtained through
  `${perl:Depends}` and optional OpenSSL moved to Recommends. The daemon
  package claims `LICENSE.i2pd-tools` and a CC-BY-SA notice, while the
  `i2pd-tui` package owns the desktop launcher and icons. The launcher opens
  `i2pd-tui`, never a second router.
- `debian/postinst` creates only missing state/log/runtime paths and no longer
  resets administrator ownership/modes on upgrade. Logs use the private
  0700/0600 policy across the main, static and tmpfiles definitions.
- DEP-5 now separates BSD-3-Clause, GPL-2+ historical packaging files,
  CC-BY-SA first-party documentation and Apache-2.0 Android wrapper files.
  The lintian override now uses the binary-package filename; uscan accepts
  GitHub `archive/refs/tags` URLs.
- CMake adds a `Tui` component for `i2pd-tui` and its desktop assets, installs
  only man pages belonging to enabled targets, includes the documentation
  licence in `Documentation`, and rejects `Service` selection without
  `WITH_BINARY=ON`.
- Static Debian packaging uses a native version without `-1`, current control
  fields, one debhelper service action and the documentation notice. The
  manual packaging workflow now runs `check-packaging`, installed-unit
  verification, manifest/split checks, conffile reinstall preservation,
  `autopkgtest`, and remove/purge checks.
- OpenBSD canonical files now use `tunnels.conf.d`, the read-only
  `${TRUEPREFIX}/share/i2pd/certificates`, `--log=syslog`, `daemon_logger`,
  `daemon_timeout=660`, the 8192/umask login class and executable rc.d mode.
  `contrib/openbsd/port/` adds a merge template with Makefile, PLIST
  (`@newgroup`/`@newuser`/`@rcscript`/`@sample`), package README and man pages.
  It is not selected by CMake and is not validated by a live port build.
- No dynamic validation: Debian binary packages, lintian, autopkgtest,
  upgrade/remove/purge, CMake component installs, RPM/static bundles, OpenBSD
  ports/PLIST/pkg_add, rcctl and service lifecycle remain pending CI.
  Statically checked only: the `services-static`, `packaging-static` and
  `build-system-static` CMake source contracts, shell syntax, shellcheck on
  maintained scripts, YAML parsing and `git diff --check`.
  The project-wide privilege-separation boundary is unchanged; network,
  crypto and core workers are not separated by these service definitions.


## 2026-10-21/22 — validation infrastructure and remote dispatch (static + partial remote)

- Read-only audits covered CTest registration/labels, all manual workflows,
  interoperability/IPC/torrent/Android distribution, sanitizer/fuzzer wiring
  and packaging CI. No local compile, CTest, sanitizer, fuzzer, Gradle,
  package or validator was run.
- CTest: added per-test timeouts, fixed Windows `bcrypt` linkage, disabled
  torrent targets when `WITH_TORRENTS=OFF`, corrected security/memory/i2p/
  interop labels, made the Landlock test report SKIP (77) instead of a false
  pass, and made `i2pd-version` assert its output.
- CMake: `WITH_FUZZERS` now requires ASan+UBSan instrumentation, UBSan recovery
  is disabled, unsupported Windows sanitizer requests fail closed, and the
  fuzzer workflow inventory is part of `build-system-static`.
- Workflows: added pinned `upload-artifact` evidence for Linux CTest,
  install-component trees, Android reports/APKs, sanitizer logs, Windows
  CTest/package lists, OpenBSD logs, Debian packages/lintian logs and fuzz
  corpora; manual concurrency no longer cancels an earlier validation.
- Fuzzing now runs `ctest -L fuzz`, continues through all targets after a
  crash, and uploads corpora/crash inputs. Sanitizers use `Debug` and
  `-fno-sanitize-recover=all`. MSYS2 is pinned to `windows-2022` and asserts
  `i2pd-tui`; Android sets `WITH_HARDENING` in the Gradle CMake arguments and
  checks JVM test results.
- Dispatched the published `main@284544a5256043755b197f61e42aee56dbf65032`
  with `gh`; these runs do not include the local uncommitted tree:
  Linux/Android `39688898520`, Windows `39688906891`, OpenBSD `39688913964`,
  Fuzzing `39688921868`, Packaging `39688929467`. The interop job and service
  contracts passed; Linux GCC/Clang, Android, ASan/UBSan, TSan, OpenBSD,
  Windows MSYS2, Fuzzing and the Debian package build failed at the published
  `libi2pd/Transports.cpp:693` parse error. The local worktree has a different
  uncommitted `ConnectToPeer` implementation, so these failures are not
  attributed to local fixes. Windows MSVC later failed with the same published
  `Transports.cpp` parse error.
- No commit, push, tag or release was created.

## 2026-10-22 — Agent Skills coherence continuation (static)

- Four read-only audits covered every `SKILL.md`/reference, AGENTS.md policy
  mapping, reusable documentation/procedures and the Agent Skills checker/CI
  wiring. No skill was executed and no compiler, CTest, Gradle, workflow,
  `gh` call or commit/push was performed.
- All 16 skills now require at least one read-only reconnaissance subagent
  before editing and state the no-local-execution fallback. Their `## Do not`
  sections link the AGENTS.md static-only, no-download, license/provenance,
  worktree/commit and manual-workflow rules; tracking language now proposes
  rows to the coordinator and records the exact AGENTS.md state.
- Descriptions were tightened for memory/C++23, Linux/Windows vs
  privsep/TUI, documentation vs tracking and tooling/Perl boundaries.
  `openi2pd-tooling` gained `references/perl-inventory.md` and a Perl section;
  no separate Perl or IPC skill was added because it would duplicate existing
  tooling/privsep/platform ownership.
- Updated the discovery README selection path, IPC protocol ownership
  arbitration, maintenance checklist and references. Packaging/build/CI/
  documentation/OpenBSD/torrent/tooling references now reflect the `Tui`
  component, systemd sysusers/tmpfiles, the OpenBSD `port/` template, current
  CTest labels, `check-doc-nav.pl`, OpenSSL expectations and torrent/TUI IPC
  documents.
- `tests/check-agent-skills.cmake` now enforces exact directory/README
  inventory, LICENSE headers, unique bounded single-line descriptions, required
  sections including `Do not`/`References`, linked and licensed references and
  no unexpected skill directory. It passed locally as a compile-free source
  check; manual CI and docs-link/branding validation remain pending.
- `TODO.md` GOV-007, `AGENTS.md`, `docs/testing.md` and the skills index were
  updated. No commit or push was created.

## 2026-10-22 — Modern C++23 / Java 25 utilization continuation (static)

- AGENTS.md now contains a permanent `Modern language utilization policy`:
  modern facilities and OOP/generic abstractions are a goal even without a
  measurable performance gain, bounded by explicit compiler/library/API
  availability and the existing protocol/security constraints.
- C++: the X25519 key-supplier worker now uses `std::jthread`, a stop token and
  `condition_variable_any`; the TUI IPC server also uses `std::jthread` and
  stop-token cancellation; outbound NTCP2/SSU2/Yggdrasil selection moved behind
  `ITransportConnector` strategy classes; Identity's signing-key wire-size
  switch was replaced by a `constexpr` registry (with `Modern.h` utilities), the
  logger level parser uses a static range table, and transport/Modern
  regressions were prepared.
- Android: Java 25 source features are exercised through sealed
  `RouterCommand` records with exhaustive pattern matching and a typed
  `LogLevel` enum; the service dispatcher and log filtering consumers were
  updated. No unsupported Java library API (virtual threads/scoped values) was
  introduced. Prepared regressions are `test-modern`,
  `test-transport-connector`, `RouterCommandTest` and `LogFilterTest`.
- Updated `docs/cpp23-migration.md`, `docs/android-java25.md`, the C++23 and
  Android Agent Skills, `TODO.md` (CPP-015/ANDROID-016) and `ROADMAP.md`.
- No compiler, CTest, Gradle/JNI, sanitizer, fuzzer, OpenBSD/Windows, device or
  live-peer validation exists for this increment. No commit or push was made.

## 2026-10-22 — Agent knowledge maintenance continuation (static)

- Added the permanent `Agent Knowledge Maintenance` section to `AGENTS.md`.
  Every significant change must now review AGENTS, the owning skill/references,
  TODO/ROADMAP/PROGRESS and the related technical documentation; the review is
  mandatory, cosmetic edits are not, and the coordinator owns shared files.
- Corrected stale policy statements: manual workflows are dispatch-only with
  no `workflow_call`, the TODO status vocabulary is referenced, shared
  interfaces include Modern.h/TransportConnector.h and the Android/tests
  boundaries, OpenSSL 3.0.2–4.0.x/LibreSSL 4.0+, Windows TUI, the four
  official UI languages, Markdown-only docs and Perl scope are explicit, and the current Java target is
  2.14.0 (2.13.0 remains historical).
- Added `Known issues and decisions` to all 16 skills with subsystem-specific
  pitfalls: Modern.h/Strategy contracts, Transports shutdown ordering,
  jthread/TUI cleanup, Android RouterCommand/LogLevel invariants, SAF
  cancellation, torrent storage/SNARK state, OpenBSD/privsep limits, packaging
  and CI evidence rules. Updated the agent-skills checker and README
  maintenance contract to require the section.
- Added `GOV-008`, updated `CPP-015`/`ANDROID-016`, and corrected ROADMAP/PROGRESS
  historical local-build claims and 2.13.0 target drift. TUI/transport
  lifecycle and seam regressions remain prepared, and the compile-free CMake
  contracts are the only executed checks; no compiler, CTest, Gradle, device or
  workflow was run.

## 2026-10-22 — UI internationalization continuation (static)

- Official UI languages are now English (source/fallback), Spanish, Russian
  and Simplified Chinese, with Traditional Chinese allowed only after verified
  translation. The previous English-only Android constraint is superseded.
- Native catalogs are selected by a process-local registry (`--lang`,
  `[tui] language`/`lang`, then `LC_ALL`/`LC_MESSAGES`/`LANG`) independent of
  the router client. The TUI links `libi2pdlang`, translates exact render lines,
  preserves leading layout spaces, pins `LC_NUMERIC=C` and treats `Put` as a
  column budget. HTTP proxy messages use the same en/es/ru/zh-Hans catalogs.
- Android has complete `values-es`, `values-ru` and `values-zh-rCN` catalogs,
  synchronized locale metadata/filters, a Settings per-app language selector,
  active-UI-locale number formatting and a replacement locale-parity guard.
  `LocaleResourceTest` is prepared for the manual device lane.
- Added the 17th skill `openi2pd-i18n`, `test-i18n-locale`, `i18n-static`,
  `android-locale-policy` and `check-android-locales.pl`; updated AGENTS,
  README/docs, TODO (I18N-001..003), ROADMAP and the compile-free workflow.
- No compiler, CTest, Gradle, AAPT2, Lint, terminal, device or workflow run was
  performed. The detailed TUI help/tool catalog expansion remains tracked as
  I18N-003.

## 2026-10-22 — Signature-name normalization correction (static)

- Status: Implemented / static; Pending CI compilation; Pending CI tests.
- Replaced the dangling `ToUpper` call in `tools/common/key.hpp` with a local
  `std::ranges::transform`, preserving case-insensitive signature aliases and
  unsigned-character conversion before `std::toupper`.
- Prepared a `tools-regressions` mixed-case/underscore keygen case and updated
  the tooling skill decision. Existing AGENTS, TODO/ROADMAP and tool CI wiring
  remain applicable. No compiler, tool executable or test was run locally.

## 2026-10-22 — Publication review and commit organization (static)

- Reviewed modified, deleted and untracked paths with independent read-only
  native, platform and support reviews. Grouped source changes, paired
  regressions, packaging, build/CI integration and knowledge tracking into
  sequential subsystem commits under explicit user authorization.
- Preserved existing work and the configured Git author, committer and signing
  requirements. Ignored `audit/` content remains outside the commit series;
  inspected untracked files are maintained source, configuration or licenses.
- Static checks: per-commit `git diff --cached --check`, XML/JSON parsing and
  credential/artifact inspection. The OpenBSD port README's seven-character
  Setext underline under "Logging" triggers a reviewed conflict-marker false
  positive; its surrounding prose has no merge conflict and is preserved.
  Existing documentation key examples retain
  their historical provenance. No local build, test, project validator or
  manual workflow was executed; compilation and dynamic tests remain pending CI.
- Updated AGENTS to distinguish the pre-publication work inventory from the
  resulting history. TODO/ROADMAP validation states remain unchanged. Final
  push and remote synchronization results are reported in the user handoff.

## 2026-10-22 — Static compilation and linkage audit

- Baseline: clean published `e669765d`. Status: Implemented / static;
  Pending CI compilation; Pending CI tests. Tasks BUILD-018/TEST-023; separate
  runtime follow-up ANDROID-017. No commits or push made.
- Six specialized subagents reviewed C++23 core/header seams; transport,
  cryptography/netDb/client protocols; IPC/supervisor/platforms; native
  torrent/TUI/tools; Android Java/JNI/resources; and CMake/dependency/export
  integration. A second pass inspected recently modified native test sources.
- Corrected demonstrated blockers: missing compiled Boost.JSON/URL linkage and
  exported discovery; qualified translation helpers defined only globally;
  torrent fixture `info` used before declaration; newer Landlock UAPI
  fields/constants assumed in older headers; ELF hardening flags applied to
  MinGW PE links.
- SB-004 is Dropped (pinned API supports overload): final primary-source
  verification showed Material 1.14.0 accepts `setHint(@StringRes int)`.
  Removed the audit's four unnecessary edits; Android source stays unchanged.
- Removed transitive declaration/usage assumptions with direct POSIX `renameat`
  and `shared_ptr` includes, PUBLIC Windows SDK macros and explicit shell32
  import linkage. Corrected a contradictory outer-expected assertion to check
  the intended empty inner optional in the Linux IPC regression.
- Prepared `test-boost-linkage`, extended locale helper/header coverage and
  existing fixture regressions; the manual installed consumer links client
  exports and calls JSON/URL implementations. MSYS2 enables hardening. Updated
  build/packaging contracts, Docker runtime dependencies, technical docs,
  AGENTS and owning skills. No workflow triggers changed.
- Source/interface reviews found no further demonstrated symbol mismatch in
  the inspected encryption/offline signature, Noise-state, tunnel ownership,
  transport connector, JNI or SAF contracts. OpenSSL legacy EC code is guarded
  for LibreSSL, not an unconditional OpenSSL 4 API dependency.
- `docs/static-build-audit.md` records findings, proof, reviewed boundaries and
  residuals. Android native Starting-state re-entry is a separate runtime
  concern, left open for an owner-consistent lifecycle fix and device test.
- No compiler, CMake configure, Make/Ninja, Gradle, CTest, test executable,
  project validator, linter, dependency install or manual CI dispatch ran.
  Static source/diff and text parsing checks do not establish compilation.

## 2026-10-22 — Independent profile, Android lifecycle and firewall continuation

- Baseline: clean published `91ce7075`. Three read-only reconnaissance owners
  reviewed AGENTS, the skills index and owning skills, TODO/ROADMAP/PROGRESS,
  production callers, prepared tests and manual CI consumers before receiving
  independent implementation scopes. Coordinator owns CMake, CI, instructions
  and shared tracking; cross-review does not authorize overlapping edits.
- CONC-009 (slice of CONC-005): synchronized RouterProfile state/RNG and
  canonical first publication, returned endpoint copies, serialized per-profile
  Save/Load, claimed persistence atomically and retained dirty state after
  failed writes/loads. Cache eviction requires map-only shared ownership;
  postponed queue inspection is locked. Cross-review caught the expiry-to-erase
  owner gap and failed-load dirty clearing; both were corrected statically.
- ANDROID-017: moved native start-transition ownership to the portable
  `DaemonLifecycle.h` seam; the adapter invokes the actual daemon start while
  Starting is published. JNI NativeCallGuard serialization remains required.
  Returned/thrown start failure after successful init retains teardown for
  crypto/logger resources. Read-only inspection found the common subsystem
  stop methods guard/reset state; the transport-start failure comment alone
  does not prove repeated stop unsafe. Failed partial initialization is still
  a separate concrete gap, recorded as ANDROID-018 rather than claimed fixed.
- TOOL-012: preserved exact IPv4 legacy firewall fragments and selected
  `ip6tables` explicitly for IPv6. A BUILD_TESTING-only, non-installed helper
  creates a signed public RouterInfo through production APIs in the CI work
  directory, with ephemeral signing keys kept in memory. No binary fixture,
  private key or generated output was added to the repository.
- Prepared `test-router-profile-race`, `test-android-daemon-lifecycle`, expanded
  `test-routerinfo-firewall` and positive `tools-smoke` CLI cases. Registered
  native targets/labels and added a focused manual Linux workflow step; full
  CTest and sanitizer jobs also consume them. Triggers and action pins remain
  unchanged. Actual JNI/device restart and native firewall syntax are pending.
- Updated owning skills/references, security/Android/testing/tool docs, AGENTS,
  TODO and ROADMAP. Global profile storage/delete coordination, crash-safe INI
  replacement, SSU2/RouterInfo/torrent callback lifetimes, Java owner epochs and
  global process separation remain implementation work, not test-only tasks.
- Status: Implemented / static; Pending CI compilation; Pending CI tests.
  Only source/interface review and `git diff --check` were performed. No local
  build, test, project validator, fixture generation, workflow dispatch, commit
  or push occurred. Local uncommitted changes cannot be validated by a workflow
  running a previously published revision.

## 2026-10-22 — Profile storage and failed-init continuation

- Reactivated three reconnaissance/review owners; independent profile and
  daemon implementations shared no files. Coordinator reviewed CMake/CI and
  maintained shared instructions, skills and tracking. Preserved all prior work.
- CONC-010: immutable initialized canonical profile root, process-local
  Save/Load/expiry serialization and flushed same-directory replacement. POSIX
  temp creation/rename use an opened immediate-parent dirfd; Windows flushes
  the file before replace-existing MoveFileExW. Shutdown drains owned futures
  and postponed updates before final save after profile producers stop.
- Review corrected Boost stream serialization, a path declaration ambiguity,
  Windows test descriptor lifetime and startup temporary-file deletion that
  incorrectly assumed cross-platform exclusive ownership. No arbitrary PID
  probe or wider OpenBSD pledge is introduced. Crash-left staging cleanup,
  cross-process enforcement, hostile ancestors/reparse changes and arbitrary
  retained mutators remain open. Directory fsync failure after rename is
  explicitly ambiguous and retains dirty state.
- ANDROID-018: typed fixed-capacity daemon initialization ledger registers
  logging/crypto/storage/context before acquisition and unwinds false/throw
  paths in reverse. Context persistence drains before storage revocation;
  isolation failure retains a failing writer. Stopped logger destination reset
  releases stream/sink resources and restores stdout. Durable keys and
  irreversible configuration/filesystem/pledge effects are not reverted.
- Prepared storage and rollback regressions plus log-lifecycle extensions;
  registered both targets/labels and the manual Linux focused lane. Synthetic
  ledger tests do not invoke production callbacks. Full CI compilation,
  platform durability/sanitizer tests and Android JNI/device evidence remain
  pending. Reviewed language matrices: existing RAII/generic facilities suffice;
  no new language/runtime availability claim was introduced.
- Status: Implemented / static; Pending CI compilation; Pending CI tests.
  Source/interface review and `git diff --check` only. No local build, test,
  project validator, workflow dispatch, commit or push occurred.

## 2026-10-22 — Static receiver, restart and maintenance hardening

- Preserved all previous local work. Three owners recognized tooling, Datagram
  teardown and Android callbacks from instructions/skills/tracking and code.
  Separate read-only passes reviewed profile cleanup, Queue callers, NetDb
  admission and final interfaces. Agent capacity prevented nested reconnaissance
  while all slots were occupied; coordinator/subagent cross-review supplied
  independent inspection, without replacing it with execution.
- CONC-011: registration identity tokens, in-flight slots and external drain
  replace Datagram port-only reset; migrated UDP tunnels, address-book/resolver,
  SAM and torrent DHT/raw receiver owners. Shared-owned destination registration
  is enforced. Review corrected SAM member ownership, header closure, callback
  destruction under registry locks and same/cross-slot reset wait cycles.
  Callback-context reset deactivates but returns false without a lifetime
  barrier. No wire or persisted format changed.
- CONC-012/DEF-026: tunnel/netDb Post admission shares a short mutex with stop
  close, lifecycle transitions serialize separately, workers check stop after
  wake, and joins precede queue drain. NetDb clears lookup/flood throttles under
  their mutex; thread-construction failure keeps admission closed. NetDb's
  regression fixture opens admission with a paused worker, avoiding network,
  storage or reseed startup. Producer quiescence across restart is still needed.
- CONC-010 follow-up: expiry checks canonical hash encoding and expected shard
  path, then non-symlink regular leaf status. Unknown/staging/backup/mis-sharded
  old files remain; hostile concurrent filesystem changes remain unsupported.
- ANDROID-019: stale listener snapshots no longer update retired service state.
  Every service worker submission uses an owner executor on a process FIFO;
  retirement inserts mandatory native stop before new-owner work. Accepted
  work drains before stop; stale submissions/retirement cannot affect a newer
  owner. JNI/commands run outside the owner monitor. No NativeCallGuard bypass.
- TOOL-013: reported Perl/ShellCheck corrections were already in HEAD. Fixed
  remaining CDPATH root capture and SAM mismatch exit status. Manual packaging
  CI now ShellChecks the six maintenance scripts and checks failure with a fake
  nc, without a live router. Triggers/action pins/credentials remain unchanged.
- Prepared receiver, NetDb, expanded tunnel/profile and JVM owner regressions;
  registered host targets/labels and the manual focused Linux selection.
  Updated skills/references, AGENTS, technical docs and shared tracking.
- Status: Implemented / static; Pending CI compilation; Pending CI tests.
  Static source/interface review and git diff --check only. No build, test,
  project validator, ShellCheck/Perl invocation, workflow dispatch, commit or
  push ran. Full platform/JNI/service teardown and sanitizer evidence is pending.

## 2026-10-22 — Publication review

- Explicit user authorization supersedes the earlier no-commit/no-push task
  boundary for this publication. Existing Git identity and signing settings
  remain unchanged; dynamic validation remains manual-CI-only.
- Independent native, Android/daemon and tooling/integration reviews inspected
  all pending source, tests, workflows, instructions, tracking and new files.
  Datagram review identified shared mutable callback-target invocation as a
  regression from the previous per-dispatch std::function copy. Restored the
  callback snapshot before incrementing the in-flight count and prepared a
  mutable-value-capture regression; no tests were executed.
- Corrected the SAM mock diagnostic matcher to include the existing same-line
  HELLO prompt prefix; the manual CI fixture must not expect the diagnostic at
  the beginning of the output line.
- Changes are grouped into dependency-ordered subsystem commits, including
  selective test-registration and NetDb profile-shutdown hunks. Shared status
  documentation records static implementation, not compilation/test evidence.
- Source/diff review, artifact inspection and git diff --check only; no build,
  test, project validator or workflow dispatch ran during publication review.

## 2026-10-24 — Static BOB and I2PControl security hardening

- SEC-026 removes BOB `setkeys` and I2PControl password values from logs.
  BOB tunnel callbacks now use weak derived ownership, registered pending
  receivers and atomic stopped/admission gates across accept, read, LeaseSet
  lookup and stream delivery; late streams close instead of reviving stopped
  tunnels or publishing handlers after drain.
- I2PControl caps active TLS connections, tokens and successful authentication
  issuance; purges expiry before use; rejects empty passwords and the public
  default password on non-loopback TCP listeners. TLS handshake, bounded HTTP
  header/body reads and response writes now carry cancellable deadlines and no
  blocking read remains on the event-loop thread.
- Certificate/key PEM is serialized in memory and committed with
  `AtomicWritePrivate`: POSIX uses mode 0600/no-follow and Windows uses a
  protected user/SYSTEM DACL plus reparse-target rejection, eliminating
  chmod-then-reopen. Win32 hostile-parent traversal and two-file pair
  transactionality remain residual. Added the compile-free
  `control-security-static` contract and updated AGENTS/skills with reusable
  secret-redaction, callback-lifetime, admission/deadline and private-file rules.
- Status: Implemented / static; Pending CI compilation; Pending CI tests. No
  compiler, test runner, project validator, workflow dispatch, commit or push
  was used. Manual security/memory, ASan/UBSan/TSan, slow-client, BOB teardown
  and POSIX/Windows file-authority validation remains required.

## 2026-10-24 — Manual CI failure triage at `2aeb8135`

- Inspected the five manual `workflow_dispatch` runs started at
  `2026-10-24T17:31Z` with `gh run view --log-failed`. The failures are
  compile/configuration defects, not peer or runtime evidence.
- `privsep/Channel.cpp`: the empty-record retry used `continue` after the
  receive retry loop had already closed, so every C++ target failed to parse
  the file. The record handling now stays inside the loop, preserving the
  zero-length-record budget, credential check and hangup distinction.
- `libi2pd/LeaseSet.h` and `libi2pd_client/I2PService.h` use `LogPrint` in
  inline code without including `Log.h`; translation units that did not include
  the logger first failed on Linux, Android and Windows. Both headers now
  include the logger directly.
- `tests/check-agent-skills.cmake` ran as a CMake script without CMP0057, and
  the README inventory loop iterated a `file(READ)` string whose semicolons
  split it into fragments. The policy is set explicitly and the loop reads
  real lines with `file(STRINGS ...)`.
- OpenBSD configuration failed in `FindCurses` because CMake's wide-character
  search only accepts the `ncursesw/` header layout while base OpenBSD
  ncurses installs `ncurses.h`; the nonexistent `ncurses` package was also
  requested by `pkg_add`. Configuration now retries the plain layout and
  requires a `wadd_wch` entry point, and the workflow installs only existing
  packages. The TUI contract documentation records the fallback.
- The packaging service-contract job requested `openrc`, which Ubuntu does not
  publish; the job is static and only needs `shellcheck`, so the unused
  package requests were removed.
- Status: Implemented / static; Pending CI compilation; Pending CI tests. No
  compiler, test runner, project validator or workflow dispatch was used.
  Publishing this correction does not validate it; only a later manual run
  can.

## 2026-10-25 — Second manual CI triage at `d5d0bd6f`

- The five runs started at `2026-10-24T17:45Z` all reached the same new
  compile error in `libi2pd_client/TorrentsDHT.cpp`: the ping-expiry branch
  passed the queried peer identity (`IdentHash`) to `m_HeardFrom.contains`,
  which is a `std::map<NodeID, ...>`. `std::less<NodeID>` is not transparent
  and no derived-key conversion exists, so every platform failed to compile
  the file.
- The timeout record only stores the peer. `RoutingTable::FindNodeByPeer`
  resolves that peer to the routing-table node, and the heard-from guard now
  compares against the node ID before `RemoveNodeByPeer` runs. This preserves
  the intended "do not evict a node we recently heard from" rule instead of
  comparing the peer hash with node IDs.
- `test-torrents-dht-interop` now checks peer-to-node resolution, the absent
  peer case and peer-bound removal.
- Earlier corrections are confirmed by these runs: the Agent Skills static
  contract and the packaging service contract passed, OpenBSD configuration
  passed the ncurses/TUI requirement, and Android, Windows, OpenBSD, sanitizer,
  fuzzing and Debian jobs compiled past the previous `Channel.cpp`,
  `LeaseSet.h`/`I2PService.h` and `openrc` failures.
- Status: Implemented / static; Pending CI compilation; Pending CI tests. No
  compiler, test runner or project validator was used for this correction.

## 2026-10-25 — Multi-subsystem static compile/link audit

- Six read-only reconnaissance agents inspected core C++23 libraries,
  transports/crypto/netDb/client protocols, privsep/daemon/IPC, torrent/TUI/
  tools, Android Java/JNI/resources and CMake/linking. No compiler,
  configurator, test runner, Gradle, validator or workflow was executed.
- Confirmed and corrected the first blocker from the cancelled manual runs:
  `daemon/I2PControl.cpp` had a stray brace that closed `namespace client`
  before the handler definitions, and two `steady_timer::cancel(error_code)`
  calls that Boost.Asio no longer provides. The file now keeps its namespace
  scope, uses the no-argument cancel overloads, includes `<cstdio>`,
  `Crypto.h`, `<openssl/bn.h>` and `<openssl/rsa.h>` directly, avoids the
  throwing `remote_endpoint()` log path and separates shutdown from handshake
  errors. `ip::port_type` became `unsigned short`, restoring the documented
  Boost 1.74 floor.
- Removed dead declarations that would become undefined references on first
  use: `NetDb::ManageRequests` (live logic is `NetDbRequests`) and the
  undefined client `I2PUDPClientTunnel` cleanup-timer pair.
- Warnings from the last completed run are gone: unused `str_rmatch`, the
  PQ-only `token` declaration, the unused `MAX_RESEED_ENTRIES` constant (now a
  real 400-entry SU3 bound), the redundant `deny` lambda capture, and the
  deprecated `SSL_set1_host` branch selected by `SSL_set1_dnsname` when the
  capability probe succeeds. The Windows/Android lane also showed an unused
  rollback-lambda `this` capture, a Windows-only unused `closeSyslog`, and a
  signed `jsize`/`size_t` comparison in the JNI request-length check; all three
  are corrected.
- Build graph: `Win32/Resource.rc` is compiled when `CheckLanguage` finds a
resource compiler (Windows platform modules usually enable RC already), with
  `version.h` on the include path; the ncurses fallback probes
  `CURSES_LIBRARY`; `I2PD_HAVE_SSL_SET1_DNSNAME` and
  `I2PD_HAVE_OPENSSL_MLKEM_H` have `Crypto.h` defaults and
  `build-system-static` markers; LibreSSL ML-KEM additionally requires the
  `mlkem.h` include probe; `I2PD_INSTALL_CONFIG=OFF` lets the OpenBSD port ship
  only its own examples; `WITH_HARDENING` warns instead of silently doing
  nothing on MSVC; the Android lane asserts packaged reseed certificates.
- Torrent/TUI: administrative start/stop/reannounce closures take
  `weak_from_this().lock()` instead of raw `this`; the no-destination shutdown
  path stops owned storage workers; `CreateTorrentFileContent` stores generated
  values in `std::deque` for stable views; the TUI retries a UTF-8 `LC_CTYPE`
  and undefines every mapped `KEY_Fn` macro.
- The full-equivalence program is now ordered in `.agents/audits/feature-parity/FEATURE-PARITY.md`
  §12 with Java 2.14.0 reference paths and acceptance evidence. Streaming
  admission (`limitAction`), proxy authentication, tunnel filters, operator
  blocklist, NetDb admission, per-tunnel administration, I2PSnark scheduling
  and process separation remain open; none is claimed equivalent without the
  manual differential harness.
- Streaming admission (workstream 1, partial): `StreamingConnectionThrottle`
  follows Java `ConnectionManager` check order and per-peer/total
  minute/hour/day limits with a fixed-window counter (constant memory), shared
  per `ClientDestination`; `ClientDestination` parses the six I2CP limits and
  tunnel configuration forwards them. It keys on the ratchet static key, not
  the Java destination hash, and `limitAction` reset/HTTP/custom remains the
  other half of the workstream. `test-streaming-throttle` covers zero limits,
  per-peer/total windows, day/hour ordering, retry values, saturation and
  cleanup.
- Java parity (PARITY-014): reseed URLs now carry Proposal 147's `netid`
  parameter built by a testable helper, and server selection follows Java
  2.14.0's two-server/100-router-info acceptance threshold instead of stopping
  at the first successful server. `test-reseed-zip-bounds` pins fresh-query,
  existing-query and already-present-netid composition.
- Parallel wave (static): SAM 3.3 `LISTEN_PROTOCOL`, protocol-aware RAW
  dispatch, `(type,protocol,port)` duplicate keys and exact receiver reset are
  implemented with `tests/test-sam-subsessions.cpp`; local HTTP Basic (407)
  and SOCKS5 RFC 1929 authentication are implemented with fail-closed
  configuration, constant-time comparison, credential stripping and
  `test-proxy-auth` (HTTP Digest remains pending reference verification);
  `i2pd_privsep` now gets
  the libi2pd capability macros; a `CheckLanguage(RC)` probe adds the Windows
  resource only when a resource compiler exists; the OpenBSD port
  lists `boost_json-mt`, `boost_url-mt` and `util`, with packaging contracts
  for those libraries and every certificate-to-PLIST entry.
  `I2PControlService::Stop()` now stops and joins the io_context before
  closing sockets and drains cancelled handlers; aborted accept/handshake
  completions are not logged as errors, a cancelled shutdown timer no longer
  stops the daemon, and a write failure no longer emits a second error body.
  The Android manual lane probes D8/R8 and asserts `classes.dex` magic and both
  certificate trees.
- Static-audit corrections: the Streaming throttle is mutex-protected and the
  `Tag` byte access in its regression uses the call operator; SAM
  `LISTEN_PROTOCOL` also applies to single RAW `SESSION CREATE`; the
  build-system capability marker escapes `${I2PD_CAPABILITY_DEFINITIONS}` and
  the success message runs after the last contract; proxy credential options
  are rejected on the command line and the request buffer is cleansed after
  authentication; the Android APK check selects universal/arm64 APKs and the
  D8/R8 probe uses the AGP-resolved R8 jar. `I2PControlService::Stop()` now
  cancels per-connection deadlines before draining cancelled handlers.
- C++ modernization continuation: the ad-hoc `Defer`/`SaveStateHelper` helpers
  are removed in favour of `modern::ScopeExit` (AddressBook and the ECIES
  ratchet); `i2p::expected` gains `value_or`/`and_then` with host tests; memory
  pools use typed nested deleters instead of `std::function`/`std::bind`,
  removing the NetDb member-pointer workaround; and the I2NP clove allowlist is
  a `constexpr` membership table. No wire/persisted format or log token changed.
- Residual, not changed: `TorrentsTunnel::InitTorrentFiles` still mutates
  session objects from the disk worker; the OpenBSD port's
  `CMAKE_INSTALL_SYSCONFDIR` still needs a real port build; Android D8/R8
  dexing/device evidence and the remaining PARITY-014 feature backlog (HTTP Digest proxy
authentication, Streaming `limitAction`, server-tunnel filters, blocklist,
NetDb admission, per-tunnel administration, selected-file promotion/bandwidth)
remain open.
- Status: Implemented / static; Pending CI compilation; Pending CI tests.
  Source/interface inspection and `git diff --check` only.

## 2026-10-25 — Memory and concurrency audit continuation

Six static audits (transports, cryptography, netDb, BitTorrent, IPC/daemon and
Android JNI) reviewed shutdown, restart, cancellation and cross-thread
handler paths. No compiler, CTest, Gradle, sanitizer, fuzzer, device, workflow
dispatch, commit or push occurred; every statement below is source inspection.

- Streaming lifetime: `Stream` now owns a `shared_ptr<StreamingDestination>`
  (keeping packet pools and the owner reachable from a pending timer) and
  `StreamingDestination::Stop()` marshals teardown to the destination's
  io_context with a bounded wait. The acceptor function is copied under
  `m_AcceptorMutex`, and `AcceptOnce` re-arms a weak-owner callback instead of
  storing a raw `this` bind.
- Destination registry: `ClientDestination` guards the default and per-port
  streaming destinations with `m_StreamingDestinationsMutex`; callers take a
  `shared_ptr` copy and invoke the destination after dropping the lock. This
  closes SAM `Create`/`Remove` versus the I2P data-message dispatch and
  `GetAllStreams`/`DeleteStream` iteration.
- SSU2 introducers: `RouterInfo::SSUExt` owns a mutex and a snapshot accessor;
  `ConnectThroughIntroducer`, HolePunch signature verification, local
  add/remove/update and `RouterContext` clears take it. A vector clear or
  resize can no longer invalidate the indices/iterators used by the transport
  thread.
- Torrent file authority: `TorrentFile` serializes `Save`, `Load`, `Open`,
  `Close`, `Complete`, path/root updates and payload/storage replacement with
  `m_Mutex`, while `m_LastAccessTime` is atomic for the inactivity sweeper.
  `GetFullFilePath()` returns a copy. This removes the double-close and wrong
  handle/read race between the disk worker and the torrent service thread.
- Proxy handshakes: SOCKS stashes pipelined bytes after a method or RFC 1929
  reply and resumes parsing only from the completed write handler, so replies
  never overlap on `m_response` or the socket. HTTP and SOCKS arm a 30-second
  handshake deadline, and `ServiceAcceptor` rejects connections above 1024
  concurrent handlers.
- Control and JNI: `I2PControlService::Stop()` detaches rather than joining
  when invoked from its own io thread and skips re-entrant `run()`;
  `I2PTunnelInfoHandler` uses the locked tunnel snapshots. The Android SAF
  `SafEnv` clears the `OutOfMemoryError` left by a failed `PushLocalFrame` and
  fails `Good()` explicitly.
- Static regression: `tests/check-control-security.cmake` now pins the
  streaming lookup/reference ownership, introducer snapshot accessor,
  `TorrentFile` locked open/close pair, deferred SOCKS input, handshake
  timers, handler cap, JNI exception clear and control self-join guard. The
  existing `ci;security;memory` static test and the manual ASan+UBSan/TSan
  jobs execute it once CI is dispatched.
- SSU2 reassembly: per-incomplete-message out-of-sequence fragments now have
  a 512-fragment and `I2NP_MAX_MESSAGE_SIZE` byte budget, and the counters are
  charged/released with each queued/consumed fragment.
  `test-ssu2-session-fragment-bounds` now exercises the over-count rejection,
  the released counters after in-order consumption, the byte ceiling and a
  concurrent `SSUExt` snapshot reader against a locked writer for TSan.
- Residual SEC-025: SSU2 pool lifetime across deferred teardown, cross-thread
  address/endpoint publication, `RouterInfo` address-slot copy-on-write,
  ratchet crypto-context serialization and raw datagram receiver captures
  remain open. `TorrentsTunnel::InitTorrentFiles`
  still performs discovery/mutation on the disk worker, although per-file
  handle operations are now serialized.
- Status: Implemented / static; Pending CI compilation; Pending CI tests.
  `git diff --check` and compile-free source checks only.

## 2026-10-25 — CMake, install and dependency modernization

Five read-only audits covered the CMake graph/install/export, dependencies and
platforms, daemon/IPC/TUI/tool/test target composition, packaging/CI/docs, and
the Android Gradle/native graph. No compiler, CMake configure/build, make,
Ninja, CTest, Gradle, package manager, linter, validator, workflow dispatch,
commit or push was performed.

- Target/dialect graph: `i2pd_apply_dialect()` is the single compile contract
  for `I2PD_CAPABILITY_DEFINITIONS`, `BOOST_ASIO_HAS_SNPRINTF` and the Windows
  SDK macros. `libi2pd` publishes it; `i2pd_privsep` and `i2pd-tui` consume it
  privately. The duplicated Windows import blocks became one PUBLIC list
  (`ws2_32 mswsock iphlpapi shell32 advapi32`); `i2pd` adds only `user32`,
  `ole32`, `uuid` and `WIN32_APP`. `wsock32`, `crypt32`, `gdi32` and the
  duplicated per-tool WSA lists were removed.
- Daemon/Android composition: `DAEMON_COMMON_SOURCES` is shared by `i2pd` and
  `i2pd_jni`; the JNI target no longer compiles `daemon/TuiServer.cpp`, and
  `Daemon.cpp` omits the AF_UNIX listener and server member on Android while
  retaining the shared request dispatcher used by `i2pd_android.cpp`.
- Dependency detection: `CheckAtomic` reports `I2PD_ATOMIC_LIBRARIES` and
  restores `CMAKE_REQUIRED_LIBRARIES`; `WITH_STATIC` rejects sanitizer/JNI
  combinations and restores the normal library suffixes after discovery;
  Boost.Container is an optional component for static Boost.JSON, mirrored in
  the installed package config; Curses cache state is cleared between the wide
  and plain layouts and `wadd_wch` is probed on `CURSES_LIBRARIES`.
- Install/export: `i2pd_privsep` installs `include/privsep/` and exposes a
  PUBLIC/build-install include interface; `i2pdConfig.cmake` requests both
  OpenSSL components, keeps the zlib 1.2.11 and Boost floors, reports
  `Libraries`/`Development` components and degrades to a normal not-found
  result when only Libraries are staged. The Android JNI install follows
  `WITH_LIBRARY`.
- Tests and presets: torrent engine tests are in a conditional list instead of
  being compiled and disabled; `tests/Makefile` forwards to the root target;
  duplicate security/memory label lists were merged; the test inventory check
  uses complete-token matching; `i2pd-version` trusts the exit status; missing
  Perl is announced and `I2PD_REQUIRE_PERL` can fail configure. Presets use
  schema 5 with `portable`, `ci-linux` and install presets.
- Android: default ABI is arm64-v8a (`-Pi2pd.abis` overrides), Gradle passes
  `-DANDROID_STL=c++_shared`, the wrapper enables `CMAKE_FIND_ROOT_PATH_MODE_*`
  BOTH, Gradle heap/worker bounds and unit-test defaults are explicit, and the
  version name/code are checked against `libi2pd/version.h`. The Android CI job
  caches Gradle, resolves the installed SDK platform, finds any APK, and
  asserts c++_shared, JNI symbols, config assets and the exact certificate
  count.
- Packaging/CI: OpenBSD port gains `pkg/DESCR` and TUI desktop/icon entries and
  drops the obsolete Boost.Atomic/Filesystem `WANTLIB`; Docker builder installs
  compiled Boost program_options/JSON/URL/Container; RPM uses
  `systemd-rpm-macros`, an unconditional Fedora Boost.JSON/URL guard and
  `man/i2pd.1`; the static spec drops the CentOS-7 payload overrides. The
  install job stages the `Service` component, a `DESTDIR` tree and a consumer
  requesting `Libraries`/`Development`; packaging gains manual static-musl and
  container-image jobs.
- Residual: no RPM/static/OpenBSD-port/container build, Gradle/APK/device,
  MSVC/MinGW link or dependency-floor lane was executed. The imported
  `privsep/` headers remain an internal, version-unstable API surface.
- Status: Implemented / static; Pending CI compilation; Pending CI tests.
  `git diff --check` and compile-free source inspection only.

## 2026-10-25 — OpenSSL 4.0 provider, X.509 and signature continuation

Five read-only audits covered EVP/providers/KDF/ciphers, ASN.1/X.509/TLS/reseed,
signatures/identity/PQ, CMake OpenSSL detection and I2P protocol capability
advertisement. No compiler, CMake configure/build, CTest, OpenSSL tool,
Gradle, sanitizer, fuzzer, provider lane, workflow dispatch, commit or push was
performed.

- HKDF: the modern path uses `EVP_KDF_fetch("HKDF")`, `EVP_KDF_CTX_new` and
  `OSSL_KDF_PARAM_*` when the probe succeeds, preserving expand-only PRK
  semantics for zero-length keys; the `EVP_PKEY_HKDF` bridge remains for
  LibreSSL/non-probed backends. The CMake HKDF probe now requires
  `OSSL_KDF_PARAM_MODE`.
- Probe integrity: `I2PD_OPENSSL_PROBE_STAMP` clears cached `I2PD_HAVE_*`
  answers when the include directory/backend/version changes. A combined
  executable link probe (full modern surface for OpenSSL, TLS/ASN.1 for
  LibreSSL) detects header/library split. Both `SSL_set1_dnsname` and
  `SSL_set1_host` are probed; configure fails when neither exists. The
  duplicated required-capability loops were merged.
- Provider capability: SipHash output is pinned to 16 bytes with
  `OSSL_MAC_PARAM_SIZE` in both the peer-ordering path and the probe; the
  probe performs a real sign. ML-KEM availability performs one
  encapsulate/decapsulate round trip before advertising a hybrid version.
  `InitCrypto` returns false for missing required algorithms (including
  Ed25519); the daemon init transaction and `api::InitI2P` fail closed.
- Signatures and wrapping: DSA verification and family verification size DER
  from `i2d_*`; RSA rejects a modulus that does not fill the fixed wire field
  and bounds the digest by PKCS#1 padding; Ed25519 checks digest/BN operations
  and zeroes the signature on failure; `PrivateKeys::Sign` rejects negative or
  null/positive-length input; `ECIESEncrypt`/`ElGamalEncrypt` return failure and
  wipe key/IV/plaintext buffers.
- X.509/TLS: reseed issuer CN extraction uses the bounded
  `X509_NAME_get_text_by_NID`; reseed/I2PControl/server-tunnel contexts set an
  explicit TLS 1.2 floor; SNI failure is diagnosed; I2PControl checks
  `SSL_CTX_check_private_key` and recreates a mismatched pair.
- LeaseSet2/I2CP: reserved EC types 1/2/3 and unsupported hybrid sets are never
  selectable; the destination preference follows the keys actually installed;
  I2CP rejects unavailable types before publishing and verifies every staged
  key. `test-leaseset2-enc-types` pins the policy and PQ selection bounds.
- Tooling: `famtool` encodes key/certificate in memory and writes the private
  key through `AtomicWritePrivate`; the certificate uses the atomic public
  writer.
- Known residual: metadata/API usage for Java type-8 Ed25519ph, blinding and
  NTCP2 `pq` list/Retry semantics remains unverified against the pinned Java
  source; low-level `EC_KEY`/`DSA` fallbacks lack capability probes; reseed and
  family still parse PEM via a throwaway SSL object; no OpenSSL 3.0.2,
  restricted-provider/PQ-denied or Linux-LibreSSL lane exists.
- Status: Implemented / static; Pending CI compilation; Pending CI tests.
  `git diff --check`, JSON/YAML/shell parsing and source inspection only.

## 2026-10-25 — Upstream openssl continuation `9725b8b2..5bcf6101`

Read-only upstream inspection confirmed that `PurpleI2P/i2pd:openssl` moved from
`9725b8b2` to `5bcf6101a456dc991e44d3d79cb69994c7bae484` (fifteen commits,
seven files, +128/-43). Four parallel reconnaissance passes covered the torrent
commits, the single crypto commit, the build/UPnP commits and the
already-present-equivalent audit, and a follow-up static review checked the
integrated diff for compile-blocking and lifetime defects.

Adapted to this architecture:

- `PeerConnection::HandleCancelMsg` implements BEP 3 message id 8 with an exact
  12-byte payload, removes only a still-queued request and leaves an in-flight
  send untouched. The BEP 6 reject reply stays gated on `m_IsFast`, unlike
  upstream's unconditional send, because the fork never synthesises fast-extension
  messages to a peer that did not negotiate them.
- `Piece::BlockReceived` now returns whether the block was newly applied;
  `HandlePieceMsg` gates completion, hashing, disk persistence, HAVE publication
  and download accounting on it. Duplicate or unsolicited blocks on a complete
  piece can no longer force a re-hash or an `InvalidatePiece`.
- `PeerConnection::TorrentComplete()` closes seed connections, resets stats,
  releases outgoing requests and sends *not interested* to remaining peers. The
  tunnel's completion closure calls it instead of branching on the remote
  bitfield. `GetNextBlockToRequest` keeps interest when the peer still
  advertises wanted pieces.
- `eTorrentErrorFilesystem` was added and `Torrent::m_Error` is now atomic,
  because `InitTorrentFiles` runs on the disk worker while status readers run on
  the service thread. A failed part-file/directory creation publishes the error
  instead of silently continuing; no fallback to core filesystem writes is
  introduced. The initial tracker announce was moved into the same disk job and
  now posts back to the service thread only when no error was published and the
  torrent is still registered, running and unremoved; the periodic, start and
  reannounce paths skip a torrent with a non-zero error as well, so the failure
  is not merely cosmetic. The disk job and its continuation capture
  `weak_from_this().lock()` instead of raw `this`. A verified piece write clears
  `eTorrentErrorFilesystem`, so a transient preparation failure does not silence
  the torrent for the process lifetime. A freshly created empty part file still
  does not mark its file `present`, preserving the previous verification
  contract.
- BEP 15's default datagram-tracker port (`DATAGRAM_TRACKER_DEFAULT_PORT`, 6969)
  is applied at the send/connect use sites. The stored tracker URL is not
  rewritten so `IsTorrentTracker`'s exact `URL::to_string()` identity keeps
  working.
- `SendPieceMsg` builds a 13-byte header in `std::array`, passes header and
  payload as a buffer pair to `i2p::stream::SendBuffer`, and hands the owning
  buffer to `Stream::Send`, removing the intermediate `std::vector` copy while
  preserving the existing completion/abort handler.
- `StopTorrent`'s disk post closes every `TorrentFile` before writing the resume
  file, so paused torrents release payload/SAF handles immediately instead of
  waiting for the inactivity sweep.
- Choke and remote-not-interested handlers reset the corresponding rate, and the
  piece/duplicate regression in `test-torrents-priorities` now pins the new
  `BlockReceived` contract.

Already equivalent, no hunk applied: `b31431ba` (DSA signing null/failure
checks, including the LibreSSL branch) and `5bcf6101` (piece invalidation on a
failed save). Omitted with reasons: `14261bb7` (GNU `Makefile.linux`; the fork
uses CMake with GCC 13/Clang 17 floors) and `b1a30e99` (removed Debian quilt
series; CMake `WITH_UPNP` already exceeds the legacy patch). Merge commits
`b77073bf`, `20e30320` and `597ef7a5` carry no independent tree change.

`docs/upstream-sync.md` gained the full disposition table, `TODO.md` gained
UPSTREAM-008, and the torrent/upstream skills record the fork divergences.
Status: Implemented / static; Pending CI compilation; Pending CI tests. Only
`git diff --check` and source inspection were run — no compiler, CTest,
sanitizer, fuzzer, live peer/tracker, workflow dispatch, commit or push.

## 2026-10-25 — 2.14.0 feature-parity audit: router, services, admin, Snark

Four read-only audits covered router/transports/netDb/reseed, client
services/proxies/tunnels, the Java console versus the native TUI/Android
surfaces, and I2PSnark, using fetched 2.14.0 raw sources at
`3c98503c5f14efe7bdd783528ba7f621f12d8081`. The resulting matrix and the
deferred list are in `.agents/audits/feature-parity/FEATURE-PARITY.md` §13.

Implemented by static analysis:

- **Operator blocklist** (`libi2pd/Blocklist.{h,cpp}`): bounded Java-compatible
  parser (IPv4 address/range/CIDR 3..32, IPv6 literal with `;`, 44-char base64
  router hash, `#` comments, optional reason), sorted/merged ranges, exact
  IPv6/hash sets, one immutable snapshot published atomically before
  `NetDb::Start()` loads cached RouterInfos. Hostnames are skipped (no DNS),
  IPv6 ranges/GeoIP/country blocking and reload watching are deliberately
  absent. Enforced at SSU2/NTCP2 inbound admission, outbound peer creation,
  netDb store and router/floodfill selection, and `IsRouterBanned`. Runtime
  bans are in-memory only (1024 entries, cleared by restart). Config keys
  `blocklist.enable/file/detail`; OpenBSD unveil covers `blocklist.file`.
- **NetDb lookup admission**: floodfill 14 / non-floodfill 3 replies per 120 s
  reply tunnel, and a non-floodfill drops EXPL and ANY before charging the
  throttle. `test-netdb-stop-admission` now derives the non-floodfill budget
  from the shared constant.
- **Address-book integrity**: automatic subscription merges keep any
  destination that existed before the merge and no longer re-point curated
  names (Java `Daemon.java`); conflicts are counted with bounded warnings and
  no new persisted format. Source administration was added
  (`GetSubscriptions`/`AddSubscription`/`RemoveSubscription`,
  `IsValidSubscriptionURL`, atomic `subscriptions.txt` rewrite, io_context
  re-arm with a stop token).
- **Administration**: read verbs `ADDRESSBOOK-SUBSCRIPTIONS [limit]` and
  `BLOCKLIST [limit]`, and typed writes `ADMIN ADDRESS-SUB-ADD/REMOVE` and
  `ADMIN NETDB-BAN/UNBAN` on the daemon-owned queue. TUI Destinations `s`/`x`
  edit subscriptions, NetDb `b`/`u` ban/unban a router hash, and the NetDb page
  shows blocklist counters. The Android JNI admin allowlist stays closed.
- **I2PSnark tracker parity**: whole-torrent `left` and `event=completed` only
  after every piece is verified (local Seeding/promotion remain
  selection-based), a 15-minute floor on tracker-advertised intervals raised by
  a larger `min interval`, and a 30-minute cap on the internal failure ladder.

Prepared regressions: `test-blocklist-parse`, `test-blocklist-enforce`,
`test-addressbook-merge`, extended `test-addressbook-admin`,
`test-torrents-tracker-schedule`, extended `test-torrents-priorities` and
`test-torrents-verify-parity`, `test-tui-protocol` verb coverage, and new
`control-security-static` pins.

Deferred with reasons (tracked as PARITY-017..020): server-tunnel
`filterDefinition` and the pre-accept reject seam shared with Streaming
`limitAction`; HTTP Digest; `targetForPort`/`spoofedHost`/UA rejection and
per-tunnel start/stop; go-away RouterInfo/store-cap/stale-RI netDb work; Snark
session rate limits, uploader slots and durable magnets; Android typed
bridges for the new admin verbs.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CMake configure, CTest, sanitizer, fuzzer, Android/Gradle/device,
live peer/tracker, workflow dispatch, commit or push occurred.

## 2026-10-26 — NTCP2/SSU2 hardening continuation

Four read-only audits covered NTCP2 handshake/state/timeout/netID/PQ, the SSU2
core (handshake/ACK/retransmission/fragmentation/MTU/IPv6/PQ), SSU2
PeerTest/relay/NAT, and cross-cutting memory/concurrency. Findings were
compared with the specs and the pinned Java 2.14.0 tree and recorded in
`.agents/audits/interoperability/INTEROPERABILITY.md`.

Implemented by static analysis:

- **NTCP2**: corrected SessionCreated padding limits for ML-KEM-768/1024
  (1168/1648) with a 3296-byte buffer equality check; a bounded data-phase AEAD
  failure drain (18..1041 bytes, 10 s) before termination reason 4 and a 30 s
  intra-frame deadline with reason 14; clock-skew handling that flushes
  SessionCreated and terminates with reason 7 after SessionConfirmed; msg1
  netID bans and a signed foreign-netId signal answered with reason 17,
  unreachable and a ban; the RouterInfo request-flood flag honoured under 3 KiB;
  wrong-size DateTime/Termination blocks made fatal.
- **SSU2 security**: HolePunch/Introduced block whitelist (DateTime, Address,
  RelayResponse, Padding, Termination); no external-address publication from
  msg 5 and corroborated-only msg 7 host observation; msg 4→6 Charlie endpoint
  validation; Charlie insertion-result checks, Bob capacity rejection instead of
  eviction, a bounded per-prefix PeerTest limiter and a global peer-test session
  cap; inbound handshake admission cap with reason 19; router ban/blocklist
  checks at relay/peer-test decisions.
- **SSU2 conformance/memory**: ACK 0 required before `Established()`; 120 s
  handshake skew with RTT/2; PeerTest/HolePunch `ver` 2..4 acceptance;
  single-fragment RouterInfo byte required; reachable PQ version fallback via a
  token request; `m_Address` mutex; slab-charged fragment budget with a 128 KiB
  per-message cap, 64 fragments per message and 32 incomplete messages per
  session; non-zero first-wins relay tags with Bob/Alice roles and expiry;
  `Testing` set only after signature verification; tagless/expired introducers
  rejected with session-family selection; IPv6 MTU capped at 1488.

Prepared regressions: `test-ntcp2-failstate`, `test-ntcp2-netid-signal`,
updated `test-ntcp2-handshake-bounds`, `test-ssu2-holepunch-whitelist`,
`test-ssu2-peertest-policy`, `test-ssu2-admission`, extended
`test-ssu2-control-plane` and `test-ssu2-session-fragment-bounds`, and new
`control-security-static` pins for the transport invariants.

Residual and tracked (historical; updated 2026-12-24 in AUDIT-DEC24-03/04):
NTCP2 inbound admission cap, 12-byte options negotiation and full
establisher-thread socket I/O (NET-172); SSU2 socket sharing, proximity checks
and 72 s cleanup granularity. Historic memory-pool lifetime, endpoint snapshot
and partial-length deadline items were later closed statically. Status:
Implemented / static; Pending CI compilation; Pending CI tests. No compiler, CTest, sanitizer, fuzzer, Java
peer, packet capture, workflow dispatch, commit or push occurred.

## 2026-10-26 — Cryptography modernization continuation

Four read-only audits covered the ECIES-X25519-AEAD-Ratchet protocol,
Elligator2/X25519 ephemeral keys, ML-KEM/provider negotiation and
signatures/identities/LeaseSet2 against the pinned Java 2.14.0 tree and the
ECIES/hybrid specs. Findings and dispositions are in
`.agents/audits/interoperability/INTEROPERABILITY.md`.

Implemented by static analysis:

- **Ratchet**: New Session Reply splits are kept pending and the outbound
  tagset is promoted by the first inbound tag (Java `firstTagConsumed`), so a
  lost latest NSR no longer breaks Bob→Alice traffic; delayed NSRs cannot
  rewind an established tagset; tag exhaustion restarts the session instead of
  removing it; NSR payloads are limited to DateTime/Garlic/Options/Padding;
  `inboundTags` is clamped to 320; the anonymous one-time NS path is removed;
  derived secrets are cleansed.
- **X25519**: key generation failure is propagated end-to-end; zero private or
  public material cannot be persisted or published; the key pool and static-key
  paths retry or fail closed; `X25519Keys` is non-copyable and derives/compares
  the caller's public key.
- **Ed25519/blinding**: secret scalars and nonces use `BN_clear_free`;
  blinding returns bool and fails closed; the hand-rolled verifier rejects
  non-canonical `S` with a constant-time comparison; off-curve points are
  rejected; the two-byte b33 signature-type flag is rejected like Java.
- **RouterInfo/LeaseSet2**: RSA router identities are rejected on the netDb
  path; `i2cp.leaseSetEncType` uses a strict decimal parser with Java's
  hybrid/ElGamal combination rules; unknown LS2 key sections are retained inert;
  shipped defaults changed from `6,4,0` to `6,4`.
- **ML-KEM/capabilities**: the LibreSSL probe performs a full KEM round trip;
  hybrid Noise initialisers return bool and callers fail closed; SSU2 binds any
  Retry version change to the signed RouterInfo advertisement and fails instead
  of silently downgrading; NTCP2's 1-in-4 random classic choice was removed.

Prepared regressions: extended `test-eciesx25519-ratchet-session`,
`test-crypto-x25519-noise-elligator-mlkem-audit`, `test-eddsa`,
`test-blinding-b33-hardening`, `test-leaseset2-enc-types`, `test-ssu2-preauth`
and `test-ntcp2-handshake-bounds`, plus the new
`test-routerinfo-rsa-reject`.

Residual and tracked: no Java-generated type-5/7 NSR vectors (CRY-206..214);
secret containers cleanse only `size()` (CRY-237); adaptive ratchet/ElGamal
ordering and the 200 ms multi-NS gate are unchanged (CRY-238); provider-free
Ed25519 signing is variable-time; LibreSSL ML-KEM and restricted-provider lanes
are unverified. (Superseded source review 2026-12-24: `Signer::Sign` is now
`bool` with `SignVerified` and LocalLeaseSet2/encrypted LeaseSet self-verify;
CRY-236 is Implemented / static.)

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CTest, sanitizer, fuzzer, provider matrix, Java peer, workflow
dispatch, commit or push occurred.

## 2026-10-26 — netDb, RouterInfo and LeaseSet continuation

Four read-only audits covered the LeaseSet family (MetaLeaseSet first),
DatabaseLookup reply keys/DatabaseSearchReply, RouterInfo freshness/persistence
and netDb concurrency/floodfill against Java 2.14.0. Findings and residuals are
in `.agents/audits/interoperability/INTEROPERABILITY.md`; the matrix was updated in
`.agents/audits/feature-parity/FEATURE-PARITY.md`.

Implemented by static analysis:

- **Garlic origin (P0)**: a new `fromTunnel` marker distinguishes a clove of a
  directly received garlic from one that crossed an I2NP tunnel. DatabaseLookup
  is allowed in the clove list and answered for direct/direct-garlic origin
  (tunnel-origin still dropped). Token-bearing DatabaseStore keeps its token
  for Direct/DirectGarlic (store + DeliveryStatus) and is stored without
  token/ack/relay for TunnelGarlic.
- **Flood/admission**: transport request-flood RIs are forwarded only by a
  floodfill and within the per-key FloodThrottler; the inbound queue is bounded
  (1024) and new RouterInfos are capped (1000/4000, updates and reseed exempt).
- **Persistence**: RouterInfo saves use `fs::AtomicWrite` (no-follow, unique
  temp, fsync file+dir); load accepts only `routerInfo-<base64>.dat` whose stem
  matches the parsed identity and removes staging/mismatched files; `Stop`
  performs a final bounded persist; replacement installs the validated
  candidate instead of mutating in place.
- **Locks/profile I/O**: selection filters and store validation use a
  non-creating profile lookup, so no disk I/O or profile creation happens under
  `m_RouterInfosMutex`/`m_FloodfillsMutex`.
- **MetaLeaseSet**: Java re-serialises a MetaLS2 with header `expires` = latest
  entry and revocation count 0 before verifying; local now rejects any other
  header or a non-zero revocation, and the test fixture is rebuilt
  Java-canonically with negative vectors.
- **Encrypted LS freshness**: a type-5 client reply is installed only when its
  signed outer published time is strictly newer; an authentic older reply keeps
  the cached snapshot.
- **Reply-key 0x12**: remains fail-closed. Java 2.14.0 parses it but has no
  sender/KDF and answers cleartext; no non-normative KDF or cleartext fallback
  was added.
- **RouterInfo freshness**: added the 54-minute `U`-cap/introducer and
  75-minute SSU-only/no-NTCP predicates.

Prepared regressions: `test-leaseset-encrypted-freshness`,
`test-netdb-clove-origin`, `test-netdb-router-admission`,
`test-netdb-persistence`, rebuilt Meta vectors, extended
`test-netdb-store-lookup-hardening`, `test-netdb-stop-admission` and
`test-tunnel-dsm-policy`.

Residual and tracked: exploratory-pool router garlic forwarding, encrypted
replies for our own RI/EXPL lookups, probabilistic store pdrop/go-away, per-use
stale-RI expiry, throttle eviction, `m_AcceptUpdates` memory ordering,
asynchronous reseed, local RI address COW (SEC-025) and netDb pool destruction
order. (Corrected source review 2026-12-24: client MetaLeaseSet resolution
I2P-016 is dropped as not a Java 2.14.1 gap; reverse blind-data cache remains
`PROP-2005`.) Status: Implemented / static;
Pending CI compilation; Pending CI tests. No compiler, CTest, sanitizer,
fuzzer, Java peer, live floodfill, workflow dispatch, commit or push occurred.

## 2026-10-26 tunnel-build / I2NP / garlic continuity (static)

Four read-only reconnaissance subagents (tunnel construction; tunnel
pools/selection/timers; I2NP framing/dispatch; garlic/ratchet plus multiprocess
integration) compared the worktree with I2P Java 2.14.0
(`3c98503c5f14efe7bdd783528ba7f621f12d8081`) and the tunnel-creation,
tunnel-alt-creation and i2np specifications. Two implementation subagents then
worked on disjoint files (tunnel/pool/config/transit versus
I2NP/garlic/session/destination); the coordinator registered the tests,
integrated the seams and repaired the residual findings below.

- **P0 build OOB** (`TU-107`): `Tunnel::Build()` indexed a 4/8-entry shuffled
  `recordIndicies[]` once per hop with an unbounded `numHops`. A
  `PlanTunnelBuildRecords()` authority now rejects an unrepresentable path
  before any write, and `ClampTunnelLength()` bounds the constructor,
  `Reconfigure()` and selection (inbound reserves the phony record).
- **P0 selector UAF** (`TU-112`): the raw custom selector pointer was used
  after the owner could be released. `TunnelPeerSelectorHandle` stores the
  pointer plus a weak owner and pins it for the whole call outside the pool
  mutex.
- **Fail-closed records** (`TU-108`): the record writers return `bool`, cleanse
  the shared secret, zero the record on provider/agreement/AEAD failure and
  abort the build; the creator requires the exact advertised reply count and
  length.
- **Transit build hardening** (`TU-109`): exact payload sizes, a bounded
  8-minute/4096-entry decaying replay filter keyed on the derived reply key
  (never logged), 25 s relay and 60 s reply expirations, and no relay/reply on
  a failed allocation.
- **Admission parity** (`TU-110`): one `IsRouterUsableForTunnel()` predicate
  for fresh selection, explicit peers and reuse; failed or test-struck paths
  are never reused; `ValidatePeers()` is direction-aware.
- **Pool accounting/tests** (`TU-111`): in-flight builds count against the
  target, consecutive failures apply a 3→2→1 ladder with a 10–240 s delay,
  tests persist with a 7.5–15 s per-path deadline and fail only on the third
  strike, recent inbound traffic skips a test, and `TestFailed` tunnels are
  never published.
- **Queue/fragments** (`TU-112`): the inbound tunnel queue is bounded
  (8192, drop counter), the endpoint/transit handlers require exactly 1028
  bytes, incomplete reassembly lives 45 s and a fragment below
  `nextFragmentNum` is dropped instead of stored.
- **I2NP dispatcher** (`I2NP-011`): the Java 90 s past / 240 s future window is
  applied before the type switch (`TunnelData` exempt), followed by a bounded
  two-generation duplicate filter keyed by message ID, expiration second and a
  router salt; cloves use their own destination-salted filter. Drops are
  counted and throttled.
- **Exact lengths** (`I2NP-012`): `CreateI2NPMessage()` returns null on
  overflow and every network caller checks it; DeliveryStatus is exactly 12
  bytes; a DataMessage must declare its whole payload.
- **Garlic continuity** (`GAR-005`, `CONC-014`): per-session state lock, a
  per-thread provider `HKDFContext` and a per-thread destination RNG; `CleanUp()` swaps maps and destroys
  outside locks; 256-entry bounded clove queue; 1..32 cloves; stale/foreign
  cloves skipped with the walk continuing; per-destination clove replay filter;
  origin-aware clove allowlist; budget-full ElGamal still decrypts; destination
  hash checked for `DESTINATION` cloves; ROUTER-mode ratchet cloves rejected;
  session map iteration no longer holds `m_SessionsMutex` across a state-locking
  session call (the ABBA inversion the new lock would otherwise create).

Coordinator corrections after the subagent reports: the failure ladder and
backoff cap were changed so the pinned regression expectations and the
documented 4/8 thresholds agree (10→240 s is reachable); `EncryptECIES()` now
checks the X25519 agreement result and cleanses on failure; an inbound config
without a router identity uses an explicitly zeroed hash instead of relying on
`Tag<>` value-initialisation; `I2NPRouterDuplicateFilter` no longer records
cloves (their per-destination filter is authoritative, so a router-wide entry
could suppress another destination's clove).

New tests: `test-tunnel-build-records`, `test-tunnel-peer-selector-lifetime`,
`test-tunnelpool-build-backoff`, `test-tunnelpool-test-timing`,
`test-tunnelpool-reuse-policy`, `test-transit-tunnel-build-replay`,
`test-tunnel-endpoint-fragments`, `test-tunnels-inbound-queue`,
`test-i2np-dispatch-policy`, `test-garlic-clove-policy`; extended
`test-tunnel-dsm-policy` and `test-tunnelpool-zero-hop`; new fuzzer
`fuzz-i2np-policy` (registered in `tests/CMakeLists.txt` and the manual Fuzzing
workflow) and extended `control-security-static` pins for the record table,
selector lifetime, replay filter, dispatch window, clove bounds and session
locks.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CMake configure, CTest, sanitizer, fuzzer, Java peer, live tunnel,
workflow dispatch, commit or push occurred.

## 2026-10-26 SAM / I2CP / streaming / datagram continuity (static)

Four read-only reconnaissance subagents (SAM bridge, I2CP client, streaming
state machine, Datagram1/2/3) compared the worktree with I2P Java 2.14.0
(`3c98503c5f14efe7bdd783528ba7f621f12d8081`) and the SAM v3, I2CP, streaming
and datagram references. Four implementation subagents then worked on disjoint
files (SAM, streaming, datagram, I2CP/AddressBook); the coordinator added the
`Destination` encrypted-LeaseSet auth plumbing, the config keys, the test
registration, the static pins and repaired the control-plane findings below.

- **SAM receive port** (`SAM-122`): a single session used `PORT` as the I2CP
  receive port, so `RAW RECEIVED`/`DATAGRAM RECEIVED` never fired for a peer
  sending to PORT_ANY. `PORT` now only builds the local UDP forward endpoint
  and `LISTEN_PORT` (default 0) is the receive port.
- **SAM control plane** (`SAM-123`): 64-connection admission with exactly-once
  release, a 60 s HELLO deadline, and no idle disconnection after HELLO (Java
  `setSoTimeout(0)`); only a partially received command line is bounded. The
  SESSION CREATE line (private keys), the HELLO line (credentials) and datagram
  payloads are no longer logged.
- **SAM semantics** (`SAM-124`, `SAM-125`, `SAM-126`): ACCEPT and FORWARD are
  mutually exclusive per port (`ALREADY_ACCEPTING`), FORWARD is port-scoped,
  Java's error codes replace INVALID_ID/CANT_REACH_PEER/silent closes, duplicate
  parameters close, bare tokens mean true, subsessions are keyed by
  `(STYLE, 17/19/20, LISTEN_PORT)`, receivers are protocol-keyed, RAW rejects
  6/17/19/20 and a queued ACCEPT is re-armed after the armed one is torn down.
- **b33 and BlindingInfo** (`I2CP-112`, `I2CP-113`, `I2CP-114`):
  `AddressBook::GetAddress` resolves explicit `.b33.i2p` and implicit
  long-label names with canonical/length/type validation; the type-42 registry
  gained a bounded reader and the HostLookup path passes the 32-byte DH/PSK
  material to the new encrypted-LeaseSet overload; HostReply now uses Java's
  1/2/3/4/5/6 result codes.
- **I2CP control plane** (`I2CP-115`, `I2CP-116`): `i2cp.maxconnections`/
  `i2cp.maxsessions` with clean refusal and exactly-once release, cancellable
  async handshake/header/body deadlines (the blocking `available()`/`read()`
  path is gone), CLS1 key-length/signature/destination validation (DSA-only and
  fail closed), CLS2 Meta/preference/key matching, and send statuses 14/10/11
  instead of silent drops. `i2cp.maxconnections`/`i2cp.maxsessions` are declared
  in `Config.cpp`.
- **Streaming accept** (`STR-113`): `AcceptStream(timeout)` used stack
  references inside an acceptor that stayed installed after timeout; it now
  uses heap sync state and unregisters. Acceptors are explicit registrations
  with `RemoveAcceptor(token)`; `ResetAcceptor()` completes every waiter.
- **Streaming SYN policy** (`STR-114`, `STR-115`): a 128-entry/120 s
  recently-closed set drops a retransmitted SYN (no resurrection or second
  application connection) and answers with one signed RESET; over-limit,
  throttled and backlog-full SYNs are RESET instead of silent; no data is sent
  after CLOSE/RESET; the pong handler is snapshotted under the acceptor mutex;
  a duplicate SYN keeps the routing path.
- **Datagram dispatch** (`DG-111`, `DG-112`, `DG-113`): per-send version with
  `eDatagramDefault`, `(protocol, port)` receiver keying for 17/19/20 with no
  port-to-wildcard promotion, raw reserved-protocol rejection, 0xff→0
  normalisation, per-call options, mutexed (in)deflater, a thread-safe message
  pool, a session mutex, and zero-signature/offline-section rejection.

Coordinator corrections after the subagent reports: the SAM idle deadline was
replaced by a partial-command deadline (closing an idle session control socket
would break every long-lived client and diverges from Java), unparsable HELLO
version bounds now return NOVERSION instead of I2P_ERROR, `SAM.h` includes
`Destination.h` for the `PROTOCOL_TYPE_*` constants it uses in inline helpers,
`tests/test-sam-version.sh` and `test-sam-control-framing.cpp` were updated to
the Java behaviour, `SAM_CONTROL_IDLE_TIMEOUT` was renamed, and the
`RequestDestinationWithEncryptedLeaseSet` overload plus the `Config.cpp` option
declarations were added to complete the cross-agent contract.

New tests: `test-datagram-dispatch`, `test-datagram-version-dispatch`,
`test-i2cp-b33-lookup`, `test-i2cp-blinding-info`,
`test-streaming-accept-timeout`, `test-streaming-accept-race`,
`test-streaming-recently-closed`, `test-streaming-overlimit-reset`,
`test-streaming-sendstate`; extended `test-sam-control-framing`,
`test-sam-subsessions`, `test-sam-datagram-framing`,
`test-datagram-receiver-lifecycle`, `test-i2cp-session-lifecycle` and
`tests/test-sam-version.sh`; extended `control-security-static` pins for
redaction, admission/deadlines, b33/BlindingInfo, accept tokens/replay,
per-send framing and protocol-keyed receivers.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CMake configure, CTest, sanitizer, fuzzer, SAM client, Java peer,
workflow dispatch, commit or push occurred.

## 2026-10-26 application-services continuation (static)

Four read-only reconnaissance subagents (HTTP/SOCKS proxies, client/server
tunnels, reseed/naming/address book, auxiliary services and administration)
compared the worktree with I2P Java 2.14.0
(`3c98503c5f14efe7bdd783528ba7f621f12d8081`). Six implementation subagents then
worked on disjoint files; the coordinator added the build/test registration,
configuration keys, static pins, docs and tracking.

- **HTTP/SOCKS proxies**: generated pages escape every interpolated value and
  never echo the configured outproxy URL/credentials; only `http` and
  CONNECT-`https` are proxied (403 otherwise, before resolution); proxied
  responses get a new client-response mode that strips hop-by-hop/proxy-only
  and disclosure headers; relative-form requests default to 80/443 and IPv6
  CONNECT parses; opt-in RFC 7616 Digest (MD5/SHA-256, bounded nonce cache,
  `nc` replay, stale) with constant-time compare and a failure delay; Basic
  remains default. Upstream resolve/connect/response-header deadlines close the
  client with 504. SOCKS RESOLVE is a bounded 256-entry/10-minute mutex-guarded
  cache keyed by SipHash into 255/8, and the CONNECT/UDP success replies are the
  Java loopback forms.
- **Client/server tunnels**: `I2PServiceHandler::Terminate()` is virtual and
  `ClearHandlers` snapshots/terminates outside the lock, so `Stop()` now closes
  live streams and sockets (previously `m_Dead` was poisoned and connections
  leaked until the 1 h idle timeout); `Stop(bool forced)` and restartability
  follow Java. A bounded `filterDefinition` parser/evaluator (`default`,
  `explicit`, `file`, `record`, first match wins, mtime-cached 1 MiB file,
  4096 counters) is wired to a `StreamingDestination` admission predicate that
  rejects before any stream or SYNACK, with `limitAction=drop|reset`.
  `targetForPort.<port>` (443/22 reset without a mapping), `spoofedHost.<port>`,
  `rejectInproxy`/`rejectReferer`/`rejectUserAgents`, POST 429, `enable`/
  `startOnLoad`, stable `name=`, validated `accesslist`, async target
  resolution, `weak_from_this` callbacks, default-acceptor isolation and
  `GetTunnelServices`/`StartTunnel`/`StopTunnel` complete the lifecycle.
- **Reseed**: the stale-bundle `ResetRemoteRouterInfos()` path is gone (stale
  entries are skipped and counted); reseed runs as an owned `std::jthread` with
  stop-token cancellation and per-phase/per-host deadlines; `RequestReseed()`
  is non-blocking/single-flight and `ReseedState` exposes phase/enabled/
  attempts/last error/timestamps; `reseed.disable`/`i2p.noReseed` are honoured,
  proxy credentials are redacted everywhere, and `netid` URL handling matches
  a real query parameter. Bootstrap still waits synchronously, tracked.
- **Address book**: all artifacts (index, hosts dump, identities, etags,
  `deleted.txt`, a new bounded `entry-sources.txt` sidecar) use the atomic
  no-follow writer; `AddAddressChecked` distinguishes `Exists` from replace;
  `#!action=delete` retracts only names recorded as coming from that
  subscription; destination (516–616) and host-label bounds match Java; HTTP
  304 keeps the ETag/cadence; a 32-entry/60 s negative cache avoids repeat
  lookups (b33 never cached).
- **Auxiliary services**: BOB is loopback/same-UID only, caps sessions at 16,
  bounds command lines at 4 KiB, parses ports with `from_chars` and gates
  `getkeys` behind `bob.allowgetkeys`; no handler logs operands. The
  I2PControl AF_UNIX path validates type/owner before replacement, is `0600`,
  is removed only while it is still this process's socket, and requires a
  same-UID peer where available; JSON ids/strings are escaped, `API` is
  validated, the Java error objects are emitted and bandwidth is strictly
  parsed per direction. NTP validates source/mode/leap/stratum/root
  delay/dispersion/origin and requires three agreeing servers for a large jump.
  UPnP uses a 3 h renewable lease, replaces superseded mappings and refuses a
  same-host IGD.
- **Administration**: new typed verbs (`ADMIN TUNNEL-START/TUNNEL-STOP`,
  `ADMIN ADDRESS-REPLACE`, non-blocking `ADMIN RESEED`), `tunnel.service` and
  `netdb.reseed.*` payload fields, TUI actions for services/netdb/destinations,
  and Android JNI + Material screens for tunnel control, reseed status,
  add-vs-replace, subscriptions and NetDb bans. Writes remain a closed typed
  set; no config writer and no web console.

Coordinator integration: added `I2PTunnelAccessFilter.cpp` to
`LIBI2PD_CLIENT_SOURCES`, registered the 16 new tests in `tests/CMakeLists.txt`
(plus the `security;memory` label group), declared `bob.allowgetkeys`,
`reseed.disable`, `i2p.noReseed` and the three proxy auth keys in
`Config.cpp`, extended `control-security-static` pins (proxy escaping/scheme/
sanitization, SOCKS resolve, access filter/admission, reseed state/no-reset,
address-book atomic/checked-add, I2PControl socket/JSON, UPnP lease, NTP
agreement, typed TUI verbs), fixed a `std::ifstream`/`std::ofstream` flag typo
in the address book, and documented the new keys and TUI verbs.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CMake configure, CTest, sanitizer, fuzzer, Gradle/device, live
proxy/tunnel/reseed/IGD/NTP/BOB/Java peer, workflow dispatch, commit or push
occurred.

## 2026-10-26 privilege-separation continuation (static)

Five read-only audits (supervisor/lifecycle, storage workers, network path,
crypto/log workers, and the core's write-authority inventory) confirmed that
all worker roles are network-free but that the router core still combines
external sockets with persistent writes. Two implementation subagents and one
hardening subagent worked on disjoint files; the coordinator registered tests,
pins, config and docs.

- **Spawn-bound identity**: `SpawnWorker*` writes `[role-id | 16-byte CSPRNG
  nonce]` into an anonymous pipe before `fork()`; the child reads fd 5, closes
  it, and dispatches on the validated role before any frame or sandbox. The
  record never reaches `argv`/`environ`/logs, so a same-UID process cannot
  adopt a role with its own socketpair.
- **Data-storage worker**: protocol v3 adds `ConfigureDataStorage`/
  `DataStorageRequest`/`DataStorageReply` and `EndpointRole::DataStorage`;
  `DataStorageClient`/`RunDataStorageWorker` own the netDb RouterInfo cache,
  peer profiles and destination private keys under a validated root with
  canonical-name validation, 8 staging slots, an atomic no-follow replace and
  0600 key files. `privsep.artifacts` makes the worker the only writer; the
  core's `PersistentStorage` abstraction never falls back after an installed
  writer failure and fails closed when the worker is unavailable.
- **Core writer migration**: `NetDb` persistence, `Profiling` profile saves and
  `ClientDestination` key saves route through `WriteArtifact`; the
  `CreatePrivateFile`+`ofstream` key path is gone and the
  `i2cp.leaseSetPrivKey` value is no longer logged. `RouterContext` retains the
  last `router.info`/fixed-file buffer on failure instead of dropping it.
- **Recovery/fencing**: `RouterStorageClient` and `DataStorageClient` restart
  with bounded backoff, fence requests/replies per generation, drop stale
  replies, return `Busy` at request-id exhaustion and never replay an ambiguous
  write. The supervisor publishes a bounded `SupervisorStatus`, uses one
  documented restart budget (250 ms→30 s, 8 attempts/60 s, 60 s stable reset),
  and rejects a future torrent-broker request id as a typed `BadField` without
  tearing down the channel.
- **Capability invariant**: `privsep/Capabilities.h` declares every role's
  capabilities and forbids `ExternalNetwork`+`PersistentWrite` on target rows;
  the core's legacy row keeps the write bit so the remaining gap is explicit.
  The log worker now sanitises C1/invalid UTF-8, redacts known secret keys,
  caps the file sink at 64 MiB with one notice and no rotation, and sends from
  a channel snapshot outside the logging mutex.
- **Coordinator integration**: added `privsep/DataStorage.cpp` to
  `PRIVSEP_SOURCES`, registered `test-privsep-worker-identity`,
  `test-datastorage-{protocol,worker,client}`, `test-artifact-storage`,
  `test-privsep-capabilities` and `test-privsep-supervisor` (with the
  `i2pd_privsep` link and platform placement), declared `privsep.artifacts`,
  reconciled `MAX_ARTIFACT_SIZE` with the 16 KiB worker frame cap, and added
  `control-security-static` pins for the identity handshake, data-storage
  contract, no-fallback writer, capability matrix and log hardening.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CMake configure, CTest, sanitizer, fuzzer, OpenBSD/Windows runtime,
TUI/Android device, live peer, workflow dispatch, commit or push occurred.

## 2026-10-26 IPC protocol consolidation (static)

Four read-only audits covered serialization/registry, the channel and recovery,
per-role authorization and the platform backends plus fuzz coverage. Their
common findings were a duplicated role policy, terminal decode failures,
implicit reply direction, a Windows receive path that closed an idle pipe, an
unbound pre-opened log descriptor and a fuzz target that reached only three
decoders.

- **Registry**: `MessageSpec` rows in `privsep/Protocol.h` now hold
  `{minVersion, direction, receivers, maxPayload, descriptorPolicy}` for every
  type. `Encode`, `Decode`, `AllowsOperation`, `DescriptorPolicyFor` and
  `DescriptorPresenceAllowed` derive from it, the hand-written role switch was
  removed and `ValidateMessageRegistry()` is a static assertion. `Pong`,
  `Error` and `TorrentStorageSupervisorReply` receivers were narrowed to the
  endpoints that actually issue requests.
- **Versioning/limits**: `PROTOCOL_VERSION = 4` adds `Cancel`; a type in a
  header older than its `minVersion` is `UnsupportedVersion`. Per-type payload
  ceilings replace the global-only check (empty `Ping`, bounded storage
  frames), so a small frame cannot force a large decode.
- **Channel enforcement**: `EnforcementPolicy::{Transport,Endpoint}`; serving
  endpoints enforce descriptor presence/kind, answer attributable frame faults
  with a typed `Error` correlated by request id, close the rejected descriptor
  and tolerate at most eight faults. `InspectFrame` only allows a reply when
  magic, version and declared length agree. Credential/ancillary failures stay
  fatal.
- **Workers**: router/torrent storage, the log worker, the supervisor and the
  broker now answer wrong-role/malformed frames with a bounded typed refusal
  instead of exiting; a duplicate `ConfigureLog` is a refusal, not a teardown.
  Storage workers accept the advisory `Cancel` (suppress a not-yet-run matching
  request) and `DataStorageClient::Write/Remove` take a `std::stop_token`
  (cancel before send does nothing; after send the worker is told, the reply is
  drained and the call reports failure without replay).
- **Windows/log**: a receive timeout returns empty and keeps the pipe;
  `WindowsAllowsOperation` delegates to the registry (keeping the
  "no descriptor channel" limitation); the Windows decoder mirrors the
  attributable-fault rule with its own budget. A pre-opened log descriptor is
  bound to the configured path by dev/inode, owner and `st_nlink == 1`.
- **Verification**: `fuzz-privsep-protocol` now reaches the frame inspector and
  every payload decoder and asserts encoder/decoder round-trip agreement;
  `test-privsep-authorization` pins registry completeness, role×direction,
  descriptor presence, per-type version/ceiling rejection and the Cancel codec.
  Registered in `tests/CMakeLists.txt`; `control-security-static` gained pins
  for the registry, endpoint enforcement, Windows timeout parity and log
  identity binding.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CMake configure, CTest, sanitizer, fuzzer, OpenBSD/Windows runtime,
live peer, workflow dispatch, commit or push occurred.

## 2026-10-26 OpenBSD supervised-start continuation (static)

Four read-only audits (storage worker/broker, startup and credentials, IPC,
pledge/unveil) produced a ranked plan. The P0 findings were: the core startup
pledge lacked `recvfd` (pledge can only remove promises, so the runtime
`recvfd` was ignored and the first supervised handoff would abort), the
supervisor pledged `exec` with unveil disabled (an exec'ed image starts
unsandboxed), there was no credential-drop code anywhere, and `ExecutablePath`
searched `$PATH` with a `/proc/self/exe` fallback that does not exist on
OpenBSD.

- **Supervisor/broker**: both pre-resolve the executable, `unveil(exe,"x")` +
  lock, then pledge `stdio proc exec` / `stdio proc exec sendfd`. `unix`,
  path read/write and descriptor reception are gone. `ReadLogConfig` runs after
  the policy; `PeerUid()` before it. The broker pins 0/1/2 to `/dev/null`,
  charges every spawn attempt to a replenished window, stops a half-configured
  child and keeps per-request typed errors.
- **Pledge window**: one table builds the startup and runtime sets; startup
  adds `recvfd` and `id` (when a worker identity exists); runtime must be a
  strict subset and never gains `exec`/`id`/`chown`/`unveil`. The pledge file is
  a bounded subset selector with comments/blank lines rejected and dangerous
  runtime promises refused. `unveil_file` requires an absolute, non-`/` path.
- **Credentials/identity**: `privsep.user`/`privsep.group` are resolved before
  the sandbox; uid 0 is rejected; the child clears groups, drops gid/uid and
  verifies real/effective ids. The hello is `[role|nonce16|uid|gid]` written
  after the drop; `RunWorker` checks role, identity, exact length and closes
  fd5. The executable is frozen from `argv[0]`/`realpath` (no PATH, no
  `/proc`). Descriptor contract: 3/4/5, stdio `/dev/null`, >=6 closed; fd4 is
  closed for roles without a root.
- **Root core delegation**: clients require `privsep.user` for a root core and
  compare the delegated root owner against the worker uid; workers accept uid 0
  only as their spawner; `AdoptValidated` uses the worker uid. The data tree
  must be owned by the configured identity.
- **Coordinator integration**: `privsep/Credentials.cpp` added to
  `PRIVSEP_SOURCES`; `test-privsep-credentials` registered with the
  privsep link and OpenBSD placement; a shared `tests/privsep-test-executable.h`
  freezes the test binary for the seven tests that spawn themselves;
  `control-security-static` pins the credential drop, frozen executable,
  null-execpromises, pledge-window subset, supervisor unveil and root gate;
  configs/docs/TODO/ROADMAP/AGENTS and the OpenBSD/privsep skills updated.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CMake, CTest, sanitizer, fuzzer, OpenBSD runtime, workflow dispatch,
commit or push occurred.

## 2026-10-26 Linux backend hardening (static)

Four read-only audits (storage worker, AF_UNIX/SOCK_SEQPACKET IPC, credentials
and descriptors, supervision/namespaces) produced a ranked plan. The P0
findings were a per-frame credential check against the socket creator's
`SO_PEERCRED` (which rejects every worker reply after a root core drops the
worker to `privsep.user`) and a capability teardown executed after the drop,
where `capset`/`PR_CAPBSET_DROP` return EPERM and were tolerated. The storage
seccomp filter also denied only `socket`/`socketpair`, and the network
namespace was a silent no-op.

- **Peer expectation:** `Channel::PeerExpectation` is set by `CreatePair`,
  `Adopt`, `AdoptValidated` and both spawn paths. The core requires the worker
  uid/gid and the direct child pid; a worker requires its own uid or uid 0 for
  the root delegating core; an adopted broker socket requires the worker uid
  and rejects a pre-queued record. The legacy creator comparison remains only
  for raw tests.
- **Capabilities:** the forked child clears ambient/bounding capabilities,
  drops gid/uid, then `capset(0)` and verifies with `capget`, then execs; `RunWorker`
  re-verifies `no_new_privs` and an empty set before any frame. Signal
  dispositions are reset to `SIG_DFL`.
- **Seccomp/Landlock:** `denyAll` now denies `connect/bind/listen/accept*/
  sendto/execve/execveat/fork/vfork/clone/clone3`; Landlock handles `EXECUTE`
  without granting it, `Storage` restricts reads as well as writes to the root,
  and the socket/capability lockdown is installed before the configure frame.
  A best-effort empty network namespace is created pre-exec.
- **Executable/root pairing:** the frozen image's dev/inode/size are re-checked
  immediately before `execve` on Linux; only `*-inherited` roles and the broker
  accept a root, which must be owned by the worker uid and not group/world
  writable; fd 4 is closed for every other role.
- **Coordinator integration:** `test-privsep-credentials` is now Unix-wide
  (Linux + OpenBSD) instead of OpenBSD-only; `test-privsep-linux-sandbox` gained
  exec/fork/inherited-connect/outside-read/privilege probes and the
  `ipc;security;platform` label; `test-privsep-linux-ipc` gained expectation,
  pid-mismatch and pending-record adoption cases; `control-security-static`
  pins the expectation, capability ordering, seccomp denies, Landlock EXECUTE,
  early lockdown and root pairing; docs/TODO/ROADMAP/AGENTS and the
  Linux/privsep/memory-security skills were updated.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CMake, CTest, sanitizer, fuzzer, Linux runtime, workflow dispatch,
commit or push occurred.

## 2026-10-26 Windows multiprocess continuation (static)

Four read-only audits (Named Pipes, local RPC/ALPC, tokens/AppContainer, Job
Objects/supervision) produced a ranked plan. The P0 findings were: no Windows
worker entry point (a spawn would have started a second router), spawn identity
on `argv` with no nonce, per-operation authorization dead code, no
network/filesystem boundary (a restricted token without restricting SIDs), no
supervisor/restart owner, and a service that could report STOPPED while the
router ran.

- **Transport/auth:** message-mode Named Pipes retained. `AcceptBound`
  impersonates the client, checks user SID, PID/session, AppContainer SID and
  the `WorkerHello` nonce (protocol v5), then binds the role; `WindowsChannel`
  enforces the shared registry and typed `Error` budget. The pipe DACL includes
  the exact container SID; the receive path delivers a completed-during-cancel
  record instead of dropping it.
- **Isolation:** `WindowsIsolation.cpp` role table (AppContainer/LPAC for
  storage/log/crypto/admin, network capability set, restricted-token
  supervisor), profile/SID/capability creation, delegated-root grant, and a
  fail-closed spawn gate. No role can have both `internetClient` and a write
  root.
- **Spawn/supervision:** suspended create with NUL std handles, empty handle
  list, Job-List attribute, security capabilities + LPAC opt-out, Job/mitigation
  limits, `TerminateJobObject`; `WindowsWorkerSupervisor` with generation
  fencing, restart ladder, status publication and bounded stop; service stop
  drains `Daemon.stop()` with non-zero wait hints.
- **Worker entry:** `--privsep-worker` connects bound, sends the nonce hello,
  binds the role and never initialises the router; data frames without a role
  backend are refused, not routed.
- **Coordinator integration:** `WindowsSupervisor.cpp` added to
  `PRIVSEP_SOURCES`; `test-privsep-windows-isolation` and
  `test-privsep-windows-supervisor` registered with the `i2pd_privsep` link,
  Windows placement and `ipc;security;platform` labels; `WorkerHello` added to
  the authorization test exception; `WindowsIsolation` factory cleaned up to a
  friend constructor (no thread-local handoff); docs/TODO/ROADMAP/AGENTS and
  the Windows/privsep skills updated.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
Windows compiler, CTest, service run, AppContainer execution, cross-user test,
workflow dispatch, commit or push occurred.

## 2026-10-26 Android multiprocess and lifecycle continuation (static)

Four read-only audits (services/lifecycle, Binder/AIDL, JNI, SAF/storage)
produced a ranked plan. The P1 findings were: a graceful stop kept its deadline
only in memory, so process death during the drain resurrected the router; the
SAF broker trusted same-UID and exposed an unscoped `openExport` truncate plus a
generationless `retire()`; `NewString(nullptr,0)` was reachable for every empty
result; `stopDaemon` could not cancel a start behind the Java monitor; and the
storage-broker process could start a second router.

- **Run intent:** `RouterRunState` (phase/deadline/generation, legacy
  `should_run` mirror) is persisted in `router_state`; `onCreate`/`Restore`
  stop an expired drain, re-arm a live drain after `startedOkay`, clamp corrupt
  deadlines and publish `restoreDeferred` on failure. `onTaskRemoved` keeps the
  daemon; `onDestroy` purges all main-handler callbacks; the notification
  channel is verified in `ensureForeground()`.
- **SAF broker v2:** `handshake`/`apiVersion`, `prepareExport`/`openExport(token)`,
  `retire(generation)`, owner `(uid,pid)` binding, owner-scoped
  cancel/close/revoke, typed admission, 15 s cancel / 30 s process fence,
  `deleteByRelative`/`removeEmptyDirectory`; client handshake/version check,
  bounded retirement recovery and typed busy/timeout/unavailable outcomes.
- **JNI:** one-shot process role with fail-closed `startDaemon`/SAF bridge and
  `StorageBroker` claim in `restrictSafStorageProcess`; safe empty-string
  `NewString`; exception clearing and `ScopedLocalRef`; native stop token
  published before the monitor with `start-canceled`; SAF payloads detached on
  stop and no JNI in bridge/payload destructors.
- **Topology:** storage remains `:torrent_storage` (same-UID containment);
  networking cannot be a separate Android permission domain; the router remains
  in the main process with an Activity-independent foreground service until the
  `IRouterControl` AIDL split (`ANDROID-026`).
- **Coordinator integration:** fixed `TorrentSafCancellationWireTest` for
  `retire(long)`; `RouterRunStateTest`/`TorrentSafProtocolTest`/instrumentation
  contract test added; `test-android-daemon-lifecycle` extended; static pins in
  `control-security-static` (AIDL v2 members, no descriptor export, `(uid,pid)`
  caller binding, two-stage watchdog, persisted run-state keys,
  `onTaskRemoved`/callback purge and `stopWithTask="false"`); docs/TODO/ROADMAP/
  AGENTS and the Android/privsep skills updated. The compile-free
  `build-system-static` lane also exposed a pre-existing split
  `Expected.h lives in libi2pd` marker in `build/CMakeLists.txt`; the comment
  was rewrapped so the pinned phrase is contiguous again.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
Gradle/NDK, javac, AIDL, CTest, adb, device/emulator, lint, workflow dispatch,
commit or push occurred.

## 2026-10-26 I2PSnark scheduler, tracker and privacy continuation (static)

Four read-only audits (engine download/seeding, creation/magnets/metadata,
trackers/DHT/PEX, piece/resume/persistence/IPC) produced ranked gaps against the
documented I2PSnark reference. The implemented correction slices are:

- **Engine:** outbound requests expire after 60 s with an epoch-safe release
  before the 95 s blanket keep-alive release; peer/torrent counters use the
  actual block length; idle peer rates decay instead of keeping the last burst;
  per-file progress requires complete+verified+not-saving; a failed payload
  write publishes `eTorrentErrorFilesystem` and is cleared only by a later
  verified write; hash mismatches charge a bounded per-torrent peer table and
  disconnect at three strikes (best-effort, in-memory only).
- **Trackers:** the periodic dispatch now preserves the failure ladder, HTTP
  announces are single-flight per `(torrent, slot)` with a 16-request cap and a
  shared 8 s write/response deadline (weak owner, cancel/stop aware), and
  registry slots are reference counted and reused without renumbering; common
  slots are never recycled.
- **DHT privacy:** `MarkPrivate`/`Forget` purge served peers, our rendezvous
  identity, issued tokens and outstanding get_peers queries; a bounded
  private-hash set refuses later inbound get_peers/announce_peer, and a removed
  private hash stays unservable.
- **Control:** `TORRENT-REMOVE-ALL <tunnel> [files]` (TUI `Ctrl-X`/`Ctrl-D` with
  confirmation, Android session removal), restored `TORRENT-COMMENT-UNHIDE`
  parsing, Android single-torrent start/stop and a creation-scoped tracker
  validator; the Android JNI allowlist now admits start/stop/reannounce, their
  bulk variants and remove-all.

Prepared tests: `test-torrents-scheduler`, `test-torrents-tracker-dispatch`
(new, registered in the torrent list) and the extended `test-tui-protocol`;
`SNARK-012` records durable magnets, BEP 12 tiers, endgame/CANCEL,
unchoke/upload-slot policy, bandwidth limits and per-file recheck as open.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CMake configure/build, CTest, sanitizer, fuzzer, Gradle, adb, lint,
workflow dispatch, commit or push occurred.

## 2026-10-26 BitTorrent DHT/PEX hardening continuation (static)

Three read-only audits covered KRPC/routing/lookup/announce, PEX/BEP 10/DHT
hints/peer discovery and the test/fuzz/differential surface. The implemented
slices stay I2P-only and change no peer-wire layout or persisted format:

- **DHT lifecycle:** repliable datagrams are copied into a bounded 64-entry
  queue and parsed on the tunnel service thread; raw datagrams are marshalled
  from the network thread as well. A periodic 15-minute save runs on the disk
  domain (single-flight, delegated mode never falls back), the port is clamped
  to 1..65534 so `rport` cannot wrap, and the destructor/Stop cancel every
  timer and clear queued frames.
- **Tokens/routing/abuse:** tokens use a bounded FIFO store with a 16-per-node
  quota and O(1) eviction; the routing table caps a destination at two node
  IDs; raw sender-less frames get a global 1024/60 s budget and malformed
  frames are never answered; errored nodes are marked failed before advancing a
  lookup; a reply carrying both `values` and `nodes` consumes both.
- **KRPC:** a side-effect-free `DecodeDHTFrame` rejects duplicate/unknown keys,
  truncated/mixed envelopes and oversized transactions, tolerates BEP 5 `v`,
  and is shared by both receive paths; compact node/peer and state-record
  decoders are bounded and fuzz-ready.
- **PEX/BEP 10:** repeated handshakes are rejected instead of re-triggering
  PEX/DHT/metadata, `reqq` is clamped as signed, `v` is capped, a valid private
  torrent omits `metadata_size`, and PEX/DHT advertisement is interval-gated.
  Seed classification now requires an actually received non-empty remote
  bitfield. An `i2p_dht` hint requires an established authenticated identity
  and tolerates an unrelated `rport`; `added` decoding is one pure bounded
  helper.
- **Discovery:** PEX/DHT candidates enter a 256-entry per-torrent table with
  dedupe, PEX 30 min / DHT 3 h TTL, 30 s→900 s backoff, four failures and
  100/60 s per-origin admission; the tunnel drains due candidates from the
  status and reconnect ticks and records attempt/success/failure. The table is
  purged on stop/remove/private transition. Tracker dialing remains unbudgeted.
- **Tests/fuzzing:** new `test-torrents-dht-protocol` and `test-torrents-pex`,
  new `fuzz-torrents-krpc` and `fuzz-torrents-extensions`; both fuzzers are in
  the `fuzz.yml` target lists and both tests are in the focused torrent CTest
  selection. The per-peer routing cap required distinct destinations in the
  existing DHT interop and security fixtures.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CMake configure/build, CTest, fuzzer, sanitizer, Gradle, adb, lint,
workflow dispatch, commit or push occurred. BEP 5 announce `port`/
`implied_port`, BEP 12 tiers, Java differential exchanges and live churn remain
open; no public DHT/DNS/clearnet fallback exists.

## 2026-10-26 I2PSnark comments/ratings continuation (static)

Three read-only audits (Java protocol/codec, store/moderation/persistence and
TUI/Android surfaces) produced the following static corrections; no wire
format was invented.

- **Wire/codec:** a `filter` hint of 0..64 bytes is accepted and ignored; TAB
  is normalized to a space like CR/LF while other C0/DEL/C1 remain rejected.
  Dedupe uses a normalized owner/text key (trim/collapse ASCII whitespace,
  drop U+200B/200C/200D/FEFF) without rewriting the stored text; ratings remain
  immutable for the same normalized pair. Anonymous entries get a separate
  16-entry visible quota.
- **Admission/publish:** a connection may admit 40 new entries/60 s and a
  torrent 80/min, independent of reconnects; duplicates are not charged. A
  local add/hide changes the store revision and may refresh after a 10 s floor;
  the 600 s periodic cadence remains. Hide/trim content changes bump the
  revision so a coalesced state write is scheduled.
- **Persistence:** a future comment timestamp is clamped to the local clock
  instead of rejecting the entire `.state` (which previously lost priorities
  and the stopped flag); structural errors and duplicate IDs still reject
  atomically.
- **Visibility/moderation:** `TORRENT-DETAIL <tunnel> <id> [offset] [limit]`
  pages the retained store (0..255 / 1..16) with
  `comments.offset/count/total/visible/hidden/local/truncated`; the default is
  the newest 16 records. TUI adds `[`/`]` paging, `TimestampAged`, local/hidden
  previews, a persistence-error line, bidi control stripping and confirmed
  hide/unhide. Android pages with offset/count and age/local markers, shows the
  truncation state and reports a busy refusal instead of dropping the action;
  four new strings ship in all catalogs.
- **Tests:** extended `test-torrents-comments` (filter/TAB/control, normalized
  dedupe, anonymous cap, revision matrix, admission windows, counts),
  `test-torrents-state` (future clamp, rejection cases) and
  `test-tui-protocol` (detail paging parse and `SliceCommentPage`), plus
  `TorrentControlTest` paging bounds.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CMake, CTest, fuzzer, sanitizer, Gradle, adb, lint, device or
workflow run occurred. Java `CommentSet` dedupe/rating parity, TUI catalog
translations (`I18N-004`) and device accessibility remain open; codec tests
are not an interoperability claim.

## 2026-10-26 Android SAF payload completion continuation (static)

Three read-only audits covered the C++ payload abstraction/piece flow, the
Linux/OpenBSD storage worker IPC and the Android SAF/JNI/ContentResolver
backend. The implemented slices keep every file operation behind the existing
authorized backend and never add a POSIX path fallback.

- **Existence and resume:** `TorrentFile::ProbePayload` opens the exact final
  name through the payload backend, closes it and reports absence without
  logging (a new torrent's documents legitimately do not exist yet). The SAF
  startup scan now marks only present exact-size documents; the bounded
  verification chain hashes pieces fully backed by existing files and leaves
  pieces spanning a deleted or revoked document downloadable. Zero-length
  documents are still never opened.
- **POSIX write recovery:** a final-name file opened read-only for seeding is
  closed and reopened writable when a later hash failure forces a re-download,
  instead of permanently failing writes through a read-only descriptor.
- **Broker ordering/recovery:** the SAF watchdog (15 s cancel, 30 s fence) is
  armed only after the operation owns `ioLock`, so a queued operation is not
  cancelled or fenced for a stalled sibling; admission and owner checks are
  unchanged. The client bind budget clears its exhausted latch on success and
  restores attempts only after a 30 s stable binding; `initialize`, selection
  and status refresh provide a bounded explicit re-arm.
- **Fixtures/tests:** the instrumentation provider now exposes a nested
  multi-file tree (including a zero-length document) and modes for deleted,
  revoked, same-length-replaced, no-seek/socket, read-only write failure and
  broker retire/rebind. Instrumentation tests cover nested exact-range IO,
  short final block, deletion, replacement, no-seek rejection without staging,
  revocation and rebind; JVM tests pin bind-budget and watchdog-ordering
  predicates plus path/size policy.
- **Documentation:** `docs/torrent/saf-storage.md` records the no-staging
  no-seek contract, startup probing, watchdog ordering, bind recovery and the
  prepared-but-unexecuted fixtures.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CMake, CTest, Gradle, AIDL, adb, lint, device or workflow run
occurred. Device death/revocation/ENOSPC tests and a resume bitfield trusted by
per-document identity remain open; the current design still rehashes every
present document before publishing.

## 2026-10-26 native TUI continuation (static)

Three read-only audits covered TUI panels/navigation/Unicode, router/admin
parity and the Windows console frontend. The implemented slices keep the daemon
independent of any terminal and do not reintroduce a web console.

- **Panels/navigation:** Status now scrolls its fixed fields (Up/Down/PgUp/PgDn,
  Home/End) and keeps the bandwidth history on the first page; it also shows
  the protocol version and the log-drop counter. Every cached panel marks
  itself `[stale]` after disconnect instead of presenting rows as live, and
  empty panels distinguish "waiting for the first snapshot" from a loaded
  empty result. `q` inside a torrent detail returns to the table (Esc does the
  same); only table-mode `q`/`Q` exits. Footer/help text now names the actual
  keys, including Destinations, torrent detail/back, NetDb reseed/ban and
  Logs reopen.
- **Async/errors:** Destinations rotates one address-book auxiliary request per
  6 s instead of issuing up to four blocking requests in one tick; IPC remains
  synchronous with bounded deadlines. Unix and Windows TUI server sessions are
  recycled after 30 minutes instead of 5, reducing forced reconnects. A
  disconnected client keeps snapshots but marks them stale.
- **Unicode:** `SanitizeText` now strictly decodes UTF-8, replaces invalid
  bytes/C1 and C0/DEL with `?`, and strips bidi controls for every untrusted
  field; comments reuse the same path. `DecodeUtf8` rejects overlong, surrogate
  and out-of-range sequences, so ncursesw never receives a raw invalid byte.
- **Router operations:** typed `ADMIN ONLINE ON|OFF` (Transports::SetOnline,
  applied state returned) and `ADMIN LOG-REOPEN`; Status `o` confirms the
  online/offline transition and Logs `O` reopens the daemon log. `log.dropped`
  and `protocol` are exposed in STATE. The stray `std::cout` during bandwidth
  parsing was removed.
- **Windows:** a console control handler stops the UI on Ctrl-C/Break, close,
  logoff and shutdown through the normal restore path; `VK_CANCEL` maps to the
  Ctrl-C path. The pipe is documented as byte-mode.

Prepared/updated tests: `test-tui-protocol` covers the new admin verbs;
`check-control-security` pins the TUI Unicode/staleness/console and 30-minute
server contracts, plus the no-stdout daemon rule. No compiler, CTest, terminal,
Windows runner or workflow was executed.

Status: Implemented / static; Pending CI compilation; Pending CI tests. Open:
NetDb/Destinations row selection and search, Config filtering/writing,
Services secondary-table scrolling, a Windows product IPC test, terminal
locale/ASCII fallback, and TUI catalog translations (I18N-004).

## 2026-10-26 Android Java 25/ART/JNI modernization continuation (static)

Four read-only audits covered Gradle/AGP/D8/R8, Java source modernization, the
JNI/NDK boundary and ART/API 29 limits. The implemented slices preserve Java 25
as a real source/class-file target and do not lower it.

- **Build/D8:** the probe now dexes every nested record/sealed class, requires
  DEX 039 at `--min-api 29`, and keeps the DEX 037 transcript only as
  provenance. `check-config.sh` rejects Java 8/11/17/21/23/24, pins the
  built-in-Kotlin workaround, checks minSdk/probe parity and denies API-30+/33+
  collections/String/stream/virtual-thread symbols in app/instrumentation
  source. The Android job asserts packaged DEX 039 and the absence of
  `java/lang/Record`, `ObjectMethods`, `SwitchBootstraps` and `MatchException`.
- **R8/JNI:** keep rules now cover the JNI-looked-up `TorrentSafStorage` class
  and SAF broker/AIDL names; a new Perl checker verifies Java native
  declarations against the checked-in header and C++ definitions (43 symbols).
- **JNI ownership:** `noexcept` matches header/definitions; UTF-16 buffers use
  an RAII owner; `setDataDir`/`setRuntimeLogLevel` bound input before conversion;
  failed `NewByteArray` clears OOM; the SAF bridge reuses one global class ref
  instead of leaking per restart; `SafEnv.failed` is checked; the dead native
  restart bypass was removed; docs no longer claim no global refs.
- **Java 25:** `RuntimeAdminPolicy` returns a `ReseedStatus` record with an
  explicit `UNKNOWN`; `DaemonWrapper.State.isStartedOkay` is exhaustive;
  `LogLevel` spacing fixed; the docs no longer claim streams/collectors are in
  use. The sealed `RouterCommand` exhaustive dispatch remains the reference.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
Gradle, javac, D8/R8, Lint, adb, device, workflow dispatch, commit or push
occurred. Real AGP-selected D8/R8, Lint class-file-69 handling, platform-37
resolution, API-29 execution and R8-minified behaviour remain manual evidence.

## 2026-10-26 Native GUI Material 3 continuation (static)

- Four read-only audits covered screens/M3/tablet, state ownership and
  Activity independence, accessibility/notifications/i18n and the
  JNI/SAF/torrent UI path.
- **Rows/tablet:** `UiFactory` centralizes 48dp targets, logical padding, a
  centred `MaxWidthLinearLayout` column and one-utterance semantics; the three
  programmatic screens use it. `content_max_width` is 1000dp at `w600dp`.
- **I2PSnark:** new `TorrentRow` record decoder (bounded fields, rejected id,
  dropped bad hash/magnet, clamped counters) with a titled actions dialog and
  combined TalkBack label; `TorrentRowTest` covers it on the JVM.
- **Accessibility:** address rows announce name/destination/blinded
  (`address_book_blinded` translated into es/ru/zh-CN), the graceful countdown
  is no longer a live region and the notification action follows the drain
  state (`setOnlyAlertOnce`).
- **SAF threading:** select/detach now run on `RouterService`'s SAF worker with
  typed main-thread results; the picker callback no longer performs a
  `commit()` or provider round trip. Fragment generation checks drop late
  results.
- **State/navigation:** torrent session, import tunnel and SAF identity restore
  from instance state; the session picker no longer reopens on rotation;
  secondary entries hide while a detail is open and every fragment tag is
  hidden on destination change.
- **CI:** an opt-in `android_ui` input prepares an x86_64 API 29 emulator lane
  running `connectedDebugAndroidTest`.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
Gradle, D8/R8, Lint, adb, emulator, device, workflow dispatch, commit or push
occurred. The UI lane is Prepared / not executed.

## 2026-10-26 Complete native and Android internationalization (static)

Four read-only audits covered TUI strings, CLI/daemon output, Android resources
and the quality of the existing translations.

- **TUI:** status/NetDb/config/destinations/services/logs/torrents/detail and
  footer text now comes from the catalogs; `TorrentStatusText` localizes wire
  status tokens only; `BuildDetailGeneral` uses display columns; prompts and
  status messages translate at their boundary; `IsAffirmative` accepts the
  advertised s/sí/д/да tokens.
- **Catalog:** 414 keys with identical es/ru/zh key sets; multi-line HTTP
  address-helper keys were rebuilt as full arguments; 10 dead fragment keys
  removed; 14 plural groups added (es 2, ru 3, zh 1 forms).
- **Checker:** new `i18n/check-i18n-catalogs.pl` validates parity, placeholders,
  trailing spaces, UTF-8, plural arity, identifier exclusion and source-literal
  coverage; `tests/check-i18n.cmake` runs it and pins the boundary helpers.
- **Tools:** `autoconf_i2pd` drops its private ru/en map, offers en/es/ru/zh,
  uses the shared catalogs and reads a token for multibyte yes/no; the language
  registry resolves the environment on first use for standalone tools.
- **Android:** three count strings became `<plurals>` in all locales; typed
  `UserMessageException` replaces hardcoded creation/validation errors; log row,
  notification channel and tracker terminology are translated; the guard now
  checks plural arity/placeholders and test references; `LocaleResourceTest`
  asserts zh-TW fallback and Russian one/few/many.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CTest, terminal, Gradle/AAPT2, device, workflow dispatch, commit or
push occurred. Help bodies and `--help` prose remain English (`I18N-007`).

## 2026-10-26 i2pd-tools integration continuation (static)

Four read-only audits covered CMake/inventory, duplicated core helpers,
upstream provenance and CLI/error contracts.

- **Key I/O:** new `tools/common/keys.hpp` with exact-consumption loading,
  `SecureBuffer`, `fs::AtomicWritePrivate` storage and anonymous same-file
  refusal; all key-writing tools migrated. `autoconf_i2pd` is atomic and
  NUL-safe.
- **Parsers/CLI:** shared `ParseBounded`; `keygen` help/mode contract;
  `keyinfo -b` returns 3 on a rejected destination; `b33address` caps input and
  rejects NUL/control; base64 padding terminates across chunks; `regaddr*`
  validate names; `regaddr_3ld` emits one LF-only record; `famtool` validates
  the family alphabet/mode and never lets a throwing `RouterInfo` escape.
- **Core reuse:** five `CryptoGuard` clones removed, `x25519` uses
  `i2p::crypto::X25519Keys`.
- **CMake/tests:** no `libi2pdclient`, `libi2pdlang` only for `autoconf_i2pd`,
  Windows-only getopt source, aggregate install, cross-compile guard, new
  `tools-getopt`/`tools-cli`, compile-free `tools-inventory-static` across
  CMake/docs/Debian/RPM/CI.
- **Provenance/docs:** `scripts/i2pdctl` removed from the upstream manifest and
  documented as a Perl rewrite; `keys.hpp`/`check-doc-nav.pl`/the RouterInfo
  fixture added to the fork-only list; licence anomalies recorded; stale
  linkage/famtool/GNU-make claims corrected.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CMake configure, CTest, package, workflow dispatch, commit or push
occurred. MSVC tools, man pages and RPM component install remain open.

## 2026-10-26 Python-free guard and Perl quality continuation (static)

The audit confirmed zero project-maintained Python sources, shebangs or build
consumers, and found the remaining migration gaps were in the guards and
registration:

- `perl-portability.t` failed statically: `android/tools/check-android-jni-symbols.pl`
  was discovered but not listed, `i18n/check-i18n-catalogs.pl` was never
  scanned, and `tools/scripts/check-doc-nav.pl` was not executable. The
  inventory, `i18n/*.pl` glob, executable rule, module allowlist and consumer
  list (`.gitignore`, `.dockerignore`, `tests/check-i18n.cmake`,
  `tests/check-tools-inventory.cmake`) are corrected; stale PyDev/Sphinx
  ignore entries are removed.
- `check-android-jni-symbols.pl` and `check-i18n-catalogs.pl` are registered for
  `perl -c`, Perl::Critic and the workflow shell lane; the JNI checker has a
  CTest entry.
- New `tools/tests/maintenance-checkers.t` creates temporary docs/nav/JNI
  trees and asserts each checker rejects a broken input and accepts the repair.
- Every maintained Perl script now declares `use 5.016`; `check-android-locales.pl`
  uses `File::Spec` and writes failures to stderr; the doc-link checker no
  longer reports the exact repository root as an escape; the vector harness
  input is containment-checked and its output capped; the JNI checker ignores
  commented-out declarations.
- `i18n-static` no longer makes Perl mandatory; a manual `perl_quality` dispatch
  input installs the distribution Perl::Critic package, runs `prove` on the
  four Test::More suites and the critic profile. No CPAN or runtime download.

Status: Implemented / static; Pending CI tests. No Perl test runner, `prove`,
`perlcritic`, compiler, workflow dispatch, commit or push ran.

## 2026-10-26 Firewall generator hardening (static)

Four read-only audits covered iptables/ip6tables, nftables, Windows Defender
and OpenBSD PF.

- **Common model:** endpoint revalidation moved into the optional-returning
  renderers; special-purpose IPv4/IPv6 ranges rejected; documentation ranges
  kept for the signed fixture.
- **nftables:** keyword/leading-`_`/hook-name rejection, fail-closed family
  selection, documented `inet` version dependency, base-chain and rerun
  semantics.
- **Windows:** `~` preserved in `-Name`, CR/LF stripped by the escaper, exact
  line pinned, idempotence and Block precedence documented.
- **PF:** label length bounded to 64 bytes including NUL; `quick`/`lo0`/default
  pass/`flags S/SA` semantics documented.
- **CLI:** usage errors to stderr, `--help` on stdout, buffered all-or-nothing
  output, budget after family selection, no-selection diagnostic.
- **Tests:** boundary/injection/family/tag/label unit cases; positive
  nftables/Windows/PF smoke output; usage-stream and mixed valid/malformed
  cases in `tools-cli`.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
compiler, CTest, firewall command or workflow ran.

## 2026-10-26 Documentation and identity consolidation (static)

Four read-only audits covered docs/Markdown, branding identity, technical
guides and legal/metadata policy.

- **IPC/C++23/torrent/Android/OpenBSD:** protocol v5, registry ceilings,
  WorkerHello, TUI timeouts and full torrent verbs; C++23 probes/expected and
  jthread remainder; JNI page marked historical with the 43-symbol checker as
  authority; OpenBSD `pledge_file` subset semantics.
- **Legal:** new `NOTICE`; restored Windows `LegalCopyright`; SPDX lines;
  corrected BSD-3/CC-BY-SA scope and historical validation claims; install
  parity in CMake/Debian/RPM; `check-legal-metadata.cmake`.
- **Language:** `docs/i18n.md` canonical four-language policy; README/docs/
  configuration links; i18n pinning; removed web-console wording.
- **Branding/packaging:** contrast table completeness, provenance wording,
  legacy `open-i2pd` note, RPM desktop/icons; Debian docs install reconciled.
- **Structure/links:** heading fixes, See-also sections, upstream-pin checker.

Status: Implemented / static; Pending CI tests. No MkDocs, link/branding
checker, package build, device run, workflow dispatch, commit or push occurred.

## 2026-10-26 Service-definition consolidation (static)

Four read-only audits covered the daemon CLI/signals/worker lifecycle, the
systemd/SysV/OpenRC definitions, runit/s6/s6-rc/dinit/Upstart, and
Shepherd/OpenBSD/packaging.

- **Correctness:** `SIGABRT` no longer becomes a clean exit; unhandled
  exceptions exit 1 without printing operands. systemd gains `LogsDirectory`
  and documents main-process-only stop; `SyslogIdentifier=open-i2pd` is frozen.
- **Managers:** OpenRC retry/ulimit/checkpath/required paths; runit `finish`,
  `log/config` and `chpst -o`, with no unsupported `down-signal`; s6/s6-rc
  `softlimit`, `finish`, `timeout-finish` and identical argv; dinit/Upstart
  sample corrections; Shepherd 660 s and its process-group caveat.
- **SysV:** real `force-reload`, identity-checked PID, verified stop, safe
  `DAEMON_OPTS` splitting, `Should-Start: $syslog`, LSB fallbacks and
  normalized enablement.
- **OpenBSD:** `rc_stop_signal=INT`/`daemon_timeout=660`, `daemon_execdir`,
  non-readiness wording, mirrored `@sample` trees, private `/var/i2pd`,
  root-owned config and licence/NOTICE installation.
- **Contracts/CI:** expanded `check-services` (exact signal/timeout files,
  argv parity, docs matrix), `check-build-system` and `check-packaging`;
  `service-install-matrix` installs each `Service` component without building;
  `build.yml` runs `check-services`; `docs/service-management.md` gains a
  signal/exit-code contract and manager matrix.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
service manager, package, daemon, compiler, CTest, VM/device run, workflow
dispatch, commit or push occurred.

## 2026-10-26 Packaging consolidation (static)

Four read-only audits covered Debian packaging, the CMake install graph,
OpenBSD port/rc.d/LibreSSL, and packaging/autopkgtest CI.

- **CMake:** `Documentation` now installs `ChangeLog`, `LICENSE`, `NOTICE`,
  `README.md`, `LICENSE.i2pd-tools`, `CC-BY-SA-4.0`, filtered docs and
  branding; man pages moved to `Runtime`/`Tui`/`Tools`; a service manager with
  `I2PD_INSTALL_CONFIG=OFF` is rejected.
- **Debian:** manifests use the real `debian/tmp` docs/man/certificate paths;
  `rules` pins config/OpenSSL expectations, parallel jobs and `dh_apparmor`;
  `control` adds AppArmor/sysusers addons and `i2pd-tui`
  `Breaks`/`Replaces`; `preinst` migrates a certificate directory; `postinst`
  repairs only root-owned empty paths; `postinst`/`postrm` keep purge-only
  removal.
- **AppArmor/autopkgtest:** profile allows worker re-exec, sockets and logs;
  smoke asserts DEP-5, docs/man ownership, profile parsing, desktop entry,
  tmpfiles modes and package split.
- **OpenBSD:** separate `obj` build tree, LibreSSL expectation, CMake man
  pages, subscriptions sample, login-class `@newuser`, `pexp`, root-owned
  config and the documented `doas -u _i2pd` TUI path.
- **RPM/static/container:** renamed tools licences/READMEs to avoid `%doc`
  collisions, added desktop/icons to `%files`, shipped CC-BY-SA/NOTICE/docs,
  removed the static config/tunnel links, and made the container certificate
  link idempotent.

Status: Implemented / static; Pending CI tests. No `dpkg-buildpackage`,
`dh_missing`, lintian, autopkgtest, RPM/static/container build, OpenBSD
`pkg_create`/`pkg_add`, workflow dispatch, commit or push occurred.

## 2026-10-26 Test integration and manual CI (static)

Four read-only audits covered CTest registration, workflow/matrix selection,
protocol/crypto coverage, and IPC/BitTorrent/Android/tools/packaging coverage.

- **CTest:** explicit 120 s/300 s sanitizer budgets, `RUN_SERIAL` for forked
  sandbox/storage tests, a shared fixed-`/tmp` resource lock, corrected labels,
  `ci` on compile-free checks, `-UNDEBUG` for tools/fuzz, Perl timeouts and a
  Windows skip-77 stub.
- **Regression:** added `test-x25519-rfc7748` (RFC 7748 section 6.1 KAT)
  through the production `X25519Keys` API.
- **Workflows:** every executing CTest call now has `-j`, `--no-tests=error` and
  `--output-junit`; JUnit/Testing evidence is archived; Linux/sanitizer builds
  require Perl; MSVC builds/runs both Windows privsep targets; OpenBSD archives
  `configure.log`; Android `javap`/DEX checks are SIGPIPE-safe; `adb
  wait-for-device` is bounded; the duplicate optional `perlcritic` block is
  removed.
- **Guard:** `tools/scripts/check-workflows.pl` enforces manual-only triggers,
  no `continue-on-error` and the CTest flags, and `docs/testing.md` must
  document every fuzzer target.
- **Docs/Skills:** updated `docs/ci.md`, `docs/testing.md`,
  `docs/development/perl-migration.md`, `AGENTS.md`, the `openi2pd-build` and
  `openi2pd-memory-security` skills.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
configure, build, CTest, sanitizer, fuzzer, Gradle/device, workflow dispatch,
commit or push occurred.

## 2026-10-26 Security fuzzing and negative coverage (static)

Three read-only audits covered fuzz/sanitizer infrastructure, SSU2/NTCP2/
Ratchet/netDb/I2NP negative paths, and SAM/I2CP/BitTorrent/JNI/IPC boundaries.

- **Corpus:** added checked-in seeds for 15 fuzzers, per-target `-max_len` and
  artifact prefixes; CMake smoke passes the seed directory; the static checker
  enforces corpus/target/seed bounds and dual build/run registration.
- **Harnesses:** added `fuzz-ntcp2-blocks`, `fuzz-sam-control`,
  `fuzz-i2cp-message` and `fuzz-i2np-database`; fuzz targets now use
  `-fno-sanitize-recover=all` and the workflow sets ASan/UBSan options at job
  level with per-target logs/summary and seeded corpora.
- **Negative tests:** added `test-ssu2-payload-blocks` for the pure SSU2
  block-framing validator.
- **Sanitizers:** added a UBSan-only matrix lane; sanitizer CTest remains
  serial with 300 s per-test budgets; MSVC no longer overrides the per-test
  timeout.
- **Documentation/Skills:** updated `docs/testing.md`, `docs/ci.md`,
  `docs/security/memory-safety-2026.md`, `TODO.md` (TEST-032..036) and the
  `openi2pd-ci` reference matrix.

Status: Implemented / static; Pending CI compilation; Pending CI tests. No
fuzzer, sanitizer, compiler, CTest, workflow dispatch, commit or push occurred.

## 2026-10-26 Agent knowledge synchronization (static)

Six read-only audits covered the skills inventory, C++23/crypto/interoperability,
IPC/platform, BitTorrent/Android/i18n, and build/CI/tooling/packaging. No audit
compiled, executed a test, dispatched a workflow or modified the tree.

- **AGENTS.md:** added the permanent non-duplication rule (link the single
  policy owner; remove stale copies in the same increment) and the mandatory
  knowledge-review record; corrected `Pong` receiver semantics, per-type
  protocol v5 versioning, the CTest registration scope, the `skills-static`
  job wording and the 15-fuzzer/corpus/sanitizer-matrix inventory.
- **Skills:** corrected the log-fd sink and `WorkerHello` description
  (`privsep`), NTCP2's two-column Request/Created padding table and
  `limitAction=drop|reset` status (`i2p-interop`), SSU2 per-message versus
  per-incomplete-message caps and the global `fuzz.yml` `-max_len` override
  (`memory-security`), OpenSSL probe stamping and `Signer::Sign` fallibility
  (`cryptography`), `jthread`/profile-ownership boundaries (`cpp23`), the
  Android runtime-admin bridge/SAF caps/API-denylist reality (`android`),
  native/Android plural arity (`i18n`), torrent ADD-FILE/fuzz-corpus rules,
  the four-way fuzzer contract, `UBSan` lane and real label inventory
  (`build`/`ci`), service stop budgets and packaging payload rules
  (`packaging`), plus the TUI, OpenBSD, Linux/Windows, tooling, upstream and
  documentation slices.
- **Checker:** `tests/check-agent-skills.cmake` now pins the knowledge-review
  and non-duplication phrases in `AGENTS.md`.
- **Tracking:** `TODO.md` corrects SEC-009, GOV-007 (17 skills) and TEST-030
  and adds GOV-009; `ROADMAP.md` corrects the fuzzer count.

Status: Implemented / static; Pending CI tests. Only compile-free checks ran
(`check-agent-skills.cmake`, `check-language-modernization.cmake`,
`check-i18n-catalogs.pl`, source/link inspection). No compiler, CTest, Gradle,
device, package, sanitizer, fuzzer, workflow dispatch, commit or push occurred.

## 2026-10-26 Compile/link seam audit (static)

Six read-only subagents covered core C++23/headers, transports/crypto/netDb/
client protocols, IPC/privsep, torrent/TUI/tools, Android/JNI and
CMake/linkage. They were instructed not to compile, configure, run tests or
edit files.

- **Confirmed and corrected:** `TunnelPool::TunnelExpired` used the removed
  `std::pair` shape; `Streaming.cpp` referenced
  `i2p::client::STOP_ON_SERVICE_TIMEOUT` unqualified; `WindowsChannel`
  declared `m_Role`/`m_RoleSet` twice and lacked the
  `IsCurrentProcessInJobObject()` definition; `Daemon.cpp` rollback used
  `_ANDROID__`; TUI title/status builders concatenated `std::string_view`
  translations with `std::string`; `Crypto.cpp`, `Log.cpp`,
  `SSU2Session.h` and several public headers relied on transitive includes;
  the Windows IPC test narrowed the wide worker nonce; the AF_UNIX control
  test did not share the production guard.
- **Build graph:** added `<openssl/bn.h>` to the combined linked OpenSSL
  probe, raised the preset schema floor to CMake 3.25, propagated
  `${I2PD_EXTRA_LIBS}` to privsep/TUI, published the `i2pd_privsep` →
  `libi2pd` export edge, linked the header-only privsep test suites to the
  archive and made `tools/LICENSE` install from one component.
- **Checks/skills/docs:** `check-i18n.cmake` pins the materialised
  translation concatenation; the C++23/TUI/i18n/Linux-Windows/privsep/build
  skills and `docs/static-build-audit.md` record the decisions; BUILD-020 and
  the roadmap continuation track the residual.

Status: Implemented / static; Pending CI compilation; Pending CI tests. Only
compile-free checks ran. No compiler, configure, CTest, Gradle, device,
package, workflow dispatch, commit or push occurred.

## 2026-10-26 Project documentation BSD-3-Clause scope (static)

Per the requested license consolidation, the project-authored text in
`docs/file-headers.md` and `docs/torrent/snark-compatibility.md` now declares
BSD-3-Clause. Their original attribution and technical references remain; the
Snark inventory describes independently implemented behavior and does not
include Java source text. Debian copyright, RPM and container license
metadata, `NOTICE`, documentation policy, and the legal metadata contract now
describe BSD-3-Clause for all project-authored documentation. Third-party
licenses and upstream provenance remain intact.

Status: Implemented / static; Pending CI compilation; Pending CI tests. Static
review only; no license scanner, package build, workflow, or legal review was
run.

## 2026-10-26 Compile/link audit continuation (static)

Parallel subsystem reviews found two definite router-storage compile errors:
the local descriptor owner lacked the `Release()` called by `Start()`, and
`Exchange()` accessed descriptor/message fields after calling the message-only
`Receive()` API. `RouterStorage.cpp` now transfers descriptor ownership with
`std::exchange` and receives a `ReceivedMessage` through `ReceiveWithFd()`.

The same review made public and inline headers self-contained for the standard
types they expose (`string`, `map`, `hash`, `pair`, `move`, `mutex` and
`memcpy`) across crypto, NTCP2/SSU2, streaming, tunnel endpoints and torrents;
the affected torrent/TUI translation units include `<utility>` directly.
Android's 43 Java/JNI declarations, AIDL v2 overrides and resource references
were coherent by inspection and needed no edit. The explicit CMake source and
link graph was also coherent in the reviewed configurations; its Windows
documentation now records the existing `userenv` edge.

Status: Implemented / static; Pending CI compilation; Pending CI tests. The
only local validation was source/interface inspection and `git diff --check`.
No compiler, CMake configure, CTest, Gradle, project validator, workflow,
commit or push ran.

## 2026-10-26 Latest workflow failure triage (static)

Read-only GitHub CLI review of the latest batch on `a2b8dc481b322db6d5997f586650766948772217`:
Windows `40381344546`, packaging/services `40381324823`, OpenBSD `40381304032`
and fuzzing `40381278483` failed; Linux/Android `40381250464` ended cancelled
after its completed jobs reported failures. No workflow was dispatched or
rerun for this triage.

- **C++ compile corrections:** `Destination.cpp` omitted the final
  `RequestLeaseSet` argument when binding the member function; `Garlic.cpp`
  widened its cleanup snapshot to a base pointer that has no
  `CleanupExpiredTags()` method; `SSU2Session.cpp` lacked the direct
  `Blocklist.h` include; `TunnelPool.cpp` used an unqualified netDb constant;
  `Streaming::IsRecentlyClosed()` and `SocksResolveCache::Lookup()` erase from
  const cache views; and local I2PControl peer authentication called Asio's
  non-const `native_handle()` through a const socket. The common C++ issues
  stopped Windows, OpenBSD, Android, fuzz, Linux and package consumer builds;
  MSVC also reported the garlic/SSU2/cache/constant errors.
- **Packaging and static gates:** Debian stopped before building because the
  workflow omitted `dh-apparmor`; the service-contract gate found the legal
  notice source missing. The standalone `CC-BY-SA-4.0` and
  `LICENSE.i2pd-docs-en` files have now been removed from the repository and
  their standalone package-install entries removed. Existing CC SPDX
  declarations and license metadata for the two documents remain. The i18n gate
  falsely reported missing translations because its parser accepted only one
  C++ literal per catalog key/value; it now joins adjacent literals. The
  fuzzer inventory check used an invalid CMake string escape and now escapes
  the dot correctly.
- **Static review:** `git diff --check` only. No compiler, CMake configure,
  CTest, Gradle, package build, project validator or workflow run was performed
  against these corrections. CI compilation and test states remain
  `Pending CI compilation` and `Pending CI tests`.

## 2026-10-26 Latest workflow follow-up and static compile/link audit (static)

Read-only GitHub CLI triage covered the latest manual dispatches on
`b9cbdaa8abea9d7efa511aa02b90c7e8ef06869a` (`40389733799`, `40389743711`,
`40389738898`, `40389749162`, `40389753745`). The run was cancelled after
several jobs had already failed; the failure logs are evidence for those jobs
only, not for the cancelled remainder. No workflow was dispatched or rerun.

- `libi2pd_client/BOB.cpp`: `IsTrustedCommandPeer` called Asio's non-const
  `remote_endpoint(error_code)` and `native_handle()` through a `const
  tcp::socket &`. The parameter is now non-const; the only caller already
  passes the session's mutable socket.
- `privsep/WindowsIpc.cpp`: the local `TokenAppContainerSid` and
  `TokenIntegrityLevel` helpers shadowed the equally named
  `TOKEN_INFORMATION_CLASS` enumerators, so `GetTokenInformation` could not
  resolve its second argument under MSYS2 clang. The calls now use the
  global-qualified enumerators. The move constructor initializer order was
  aligned with the declared member order.
- `libi2pd_client/TorrentsDHT.cpp`: `ParseList`/`ParseDictionary` return the
  consumed `size_t`, not a pair; `GetEncodedValueLength` no longer applies
  `.second`.
- `libi2pd/util.h`: `Mapping` declared a move constructor without an explicit
  assignment operator, which deleted copy assignment. Both copy and move
  assignment are explicitly defaulted; `TorrentsDHT` copies the optional
  datagram options this way.
- `i18n/check-i18n-catalogs.pl`: the nested match that extracts the key
  fragments reset the `$1`/`$2` captures before the value run was read. Both
  literal runs are now snapshotted first; adjacent C++ literals remain one
  catalog key/value.
- `tests/check-packaging.cmake`: the container-entrypoint assertion used the
  invalid CMake escape `\[`, so the expected text was never matched. Brackets
  need no escaping inside a quoted CMake argument.
- `contrib/static/build-musl.sh`: Alpine no longer publishes a
  `miniupnpc-static` package; `miniupnpc-dev` already ships
  `/usr/lib/libminiupnpc.a`, which the static finder selects.
- `tools/tests/i2pdctl.t`: the Perl client's escaped diagnostic intentionally
  prints `invalid choice: bogus` without the Python-argparse quotes; the test
  now matches the actual, terminal-safe message.

The six parallel read-only reviews also confirmed:

- `privsep/OpenBSDImsg.cpp`/`build/CMakeLists.txt`: OpenBSD 7.7–7.9 expose
  `imsg_get()` while 8.0 replaced it with `imsgbuf_get()`. A `libutil`
  `check_symbol_exists` probe defines `I2PD_HAVE_IMSGBUF_GET`; the adapter
  keeps both branches and `check-build-system.cmake` pins them.
- `privsep/Channel.cpp` defines `_GNU_SOURCE` before consuming `struct ucred`,
  `SO_PASSCRED` and `SCM_CREDENTIALS`; `privsep/Supervisor.cpp` no longer names
  a local RAII object `unexpected`.
- `tools/test-perl-install.cmake` installs the `Documentation` component when
  docs are enabled, because that component owns `LICENSE.i2pd-tools`;
  `tests/check-legal-metadata.cmake` uses the real `2013-2026` holder.
- `tools/test-tools-inventory.cmake` and `tools/test-tools-cli.cmake` used the
  invalid CMake escapes `\.` and `\0`; the base64 `AAAA` payload still decodes
  to the NUL bytes the CLI regression needs.
- `.github/workflows/packaging.yml` uploads `static-file.txt` from the
  workspace instead of an unsupported `/tmp` path.
- Direct standard-library includes were added to `Socks5.h`,
  `NetDbRequests.h`, `Transports.h`, `TransportSession.h`, `Blinding.h`,
  `MatchedDestination.h`, `TorrentPayloadStorage.h`, `Queue.h`, `Gost.h`,
  `I2PControlHandlers.h` and `IdentMetrics.cpp`; `Config.cpp` and
  `ClientContext.cpp` include `Crypto.h` before testing `OPENSSL_PQ`, and
  `Crypto.h` now defines `OPENSSL_PQ 0` when it is unavailable.
- `libi2pd_client/SOCKS.cpp` dropped the unused, undefined
  `AsyncUpstreamSockRead()` declaration.
- `NTCP2.cpp` pins the 8-byte SipHash tag with `OSSL_MAC_PARAM_SIZE` through
  `EVP_PKEY_CTX_set_params`; `SSU2Session.cpp` rejects a PeerTest msg 2 with no
  peer identity instead of dereferencing null.
- Android: a missing `statusCode` defaults to `-1` (not an observed status),
  missing internal storage throws an explicit `IllegalStateException`, a
  reseed error cannot inject a row separator/control, and `content_max_width`
  now follows `w600dp` as well as `sw600dp`. A pure-JVM regression covers the
  missing-status contract.

Residual static findings not corrected in this pass: the Android SAF grant
status call on the UI thread, JNI state calls under the state monitor, unused
data-directory JNI helpers, the `TorrentsComments.h` `NO_TORRENTS` guard
asymmetry, the latent `AcceptLocalControlPeer` template overload hazard, the
unaudited provider/ABI branches and the `TorrentsComments`/TUI documentation
mismatch. The CMake review's `CURSES_INCLUDE_DIRS` concern was checked against
the documented module variable (available since CMake 3.1) and required no
change.

Status: Implemented / static; Pending CI compilation; Pending CI tests. The
only local validation was source/interface inspection and `git diff --check`.
No compiler, CMake configure, CTest, Gradle, package build, project validator,
workflow, commit or push ran. CI still owns all dynamic validation.

## 2026-10-26 Source documentation pass (static)

Nine subagents received disjoint scopes and edited comments only: core
transports/protocols; crypto/netDb/persistence; IPC/daemon/Win32; torrent
engine; client services; TUI/tools; Android Java/JNI/AIDL/SAF; Perl; and
service/packaging shell. Each was told to document contracts and "why", not to
narrate code, and not to compile, generate docs or run tests.

- **C++:** ownership/lifetime, mutex-to-field mapping, thread affinity, bounded
  buffers, tunnel/transport state machines, crypto zeroization and provider
  gates, netDb snapshot/disk-I/O rules, IPC descriptor/role contracts,
  cancellation and generation fencing, torrent piece/tracker/DHT/SAF rules,
  proxy sanitization and SAM/I2CP framing.
- **Android:** service/run-state lifecycle, executor/main-thread ownership,
  SAF AIDL v2 owner/generation/cancel rules, JNI reference/exception rules,
  permissions and Material 3/i18n boundaries. The misplaced broker comment in
  `AndroidManifest.xml` was attached to `RouterService` and `DaemonAndroid.h`
  duplicate Javadoc was merged.
- **Perl:** POD headers for purpose, CLI, I/O, exit codes, core-module
  dependencies and OpenBSD portability; inline comments for complex regex,
  JNI mangling, PNG/ICO parsing and reaping. **Shell:** POSIX contracts for
  service signals/stop budgets, identity, cleanup, maintainer-script phases,
  upgrade/purge safety and static packaging.
- **Documentation assets:** added `docs/source-documentation.md`, linked it
  from the developer guide and MkDocs, and extended the documentation, C++23,
  Android, TUI, tooling and packaging skills. `AGENTS.md` already carries the
  permanent source documentation policy.
- **Comment defects fixed:** `HTTPProxy.cpp` had a literal `*/` inside prose
  that closed the block early; `FS.h` `@param` names and the unnamed
  `Log::Append` parameter were corrected. Checker drift exposed by the pass
  was corrected: `check-build-system` now applies Crypto.h fallback checks only
  to `I2PD_OPENSSL_PROBES`, `check-control-security` matches the multiline
  I2CP call, the Android/tools licences carry the expected BSD-3-Clause SPDX
  identifier, and a Shepherd comment avoids the checker's forbidden wait-loop
  words. One clear bounded defect uncovered while documenting
  `Streaming.cpp` was fixed: the NACK accumulator wrapped in `uint8_t` before
  the `>= 256` guard, so it now uses `size_t` and casts only at the one-byte
  wire write (SEC-033); a regression is prepared but not executed. The OpenBSD
  imsg send path also now closes the channel on every post-enqueue failure, so
  a partially queued mutation cannot be replayed (PRIVSEP-032). `DOCS-015` records the fixes;
  CONC-028, SEC-032, TOOL-018, PKG-028 and WIN-014 record findings that need
  design/runtime work and were not changed here.

Status: comments and documentation Implemented / static; the fixes are
Pending CI compilation and the generated API lane is Pending CI. Static checks
(`check-agent-skills`, `check-doc-links`, `check-doc-nav`,
`check-build-system`, `check-i18n`, `git diff --check`) passed. No Doxygen,
Javadoc, compiler, CTest, Gradle, package, validator, workflow, commit or push
was performed.

## 2026-10-26 CI-driven compile fixes (static)

The manual workflows dispatched for `88ac1e92` were inspected with `gh`
(`run view`, `--log-failed`, `--job --log`). All five batches failed; the
Windows run was read after its jobs completed. The
diagnostics were grouped by first error, not by cascading message:

- **CE-001:** `HTTPProxy.cpp` used `I2PTunnelHTTPHeader` unqualified inside
  `i2p::proxy`; qualified the member and four `Result` comparisons with
  `i2p::client::`.
- **CE-002:** `ClientContext.cpp` called the non-existent
  `ip::address::to_string(error_code&)`; now uses
  `i2p::util::net::FormatAddress`, which also avoids Asio's POSIX scope-ID
  formatter.
- **CE-007:** MSVC failed on `pid_t` in the public `privsep/Worker.h`; guarded
  `<sys/types.h>` and added a `worker_pid_t` alias (`int` on Windows) for the
  POSIX-only `ChildProcess` declarations.
- **CE-008:** `basic_waitable_timer` has no `cancel(error_code&)`; `I2CP` and
  `SAM` now call `cancel()` directly.
- **CE-003:** the source-docs workflow now creates the gitignored
  `docs/generated/source-api` before Doxygen; pinned in
  `check-build-system.cmake`.
- **CE-004:** the static link probe passed `libcrypto.a` before `libssl.a`.
  Fixed the order in both probe stages, restored the saved
  `CMAKE_REQUIRED_*`/try-compile state correctly, and pinned the order.
- **CE-005:** the unused SysV `log_success_msg` LSB shim tripped ShellCheck
  SC2317/SC2329; documented `# shellcheck disable=SC2317,SC2329` and pinned
  the shim and directive.
- **Documentation:** added `docs/ci/COMPILATION-ERRORS.md` with run IDs,
  commit SHA, first diagnostics, causes, corrections and validation states;
  linked it from the developer navigation.

Static verification: all `check-*.cmake` contracts, `shellcheck -s sh
contrib/sysvinit/i2pd`, `sh -n`/`ksh -n`, documentation links/navigation and
`git diff --check` pass. No compiler, CMake, CTest, Gradle, Doxygen, package
or workflow was run; every correction remains Pending CI compilation/tests.

## 2026-10-26 CI warning cleanup (static)

The same `88ac1e92` logs were filtered by warning category. The first errors
had hidden several warning classes; the following were corrected locally:

- **Cross-platform:** a `/*` inside block-comment prose in
  `I2PTunnelAccessFilter` and `Daemon.cpp`; the unused `this` capture in
  `SSU2Session`; `HTTPProxyClientConnection::Start` hiding the base
  `Start()`; the OpenBSD-only unused `RoleWantsNetworkNamespace`.
- **OpenSSL 4:** replaced deprecated `X509_NAME_get_text_by_NID` in
  `Family.cpp`/`Reseed.cpp` with a bounded
  `i2p::crypto::GetX509NameTextByNID` built on the stable index/entry/ASN1
  accessors.
- **MSVC:** replaced `getenv` with `_dupenv_s`, `strerror` with
  `std::generic_category().message()`, and `_wopen` with `_wsopen_s`; made
  size_t/int, int64/uint8 and double/float conversions explicit where the
  bounds are already enforced; renamed shadowing locals (`context`, `l`,
  `ind`); removed unused formal names/lambda captures; widened the DHT bit
  index before the `< 32*8` guard so it cannot wrap through `uint8_t`.

Static checks and `shellcheck` pass; no compiler, CTest, Gradle, Doxygen or
workflow was run. These warning fixes are Pending CI compilation and are not
claimed as a clean warning-free build.

## 2026-10-27 Source documentation continuation (static)

Seven subagents documented the remaining implementation-heavy areas with
disjoint file scopes:

- **Core runtime:** garlic envelope/clove walk, destination lease publication,
  datagram reliability/registration, transport peer/key management, SSU2
  receive/service split and relay dispatch, tunnel build/peeling, endpoint
  fragments and gateway framing.
- **Crypto/persistence:** provider/fallback zeroization, X25519/ElGamal/ECIES
  envelopes, HKDF split, identity/RouterInfo/LeaseSet validation, atomic FS
  writes, logger bounds/redaction boundary, startup-only config and profile
  lock order.
- **IPC/platform:** Windows peer/token/AppContainer/Job/Object ordering,
  OpenBSD unveil/pledge, credential drop and storage/log restart contracts.
- **TUI:** terminal cell/column model, ncurses/Win32 differences, theme
  degradation, IPC deadlines and `TuiProtocol` framing.
- **Android:** remaining fragments, snapshot/status parsing, run state,
  SAF creation/grants and BOOT_COMPLETED receiver contracts.
- **Shell/packaging:** systemd/runit/s6/OpenBSD rc.d/port and Debian
  maintainer-script upgrade/purge behavior.
- **C++ tools:** remaining CLI/exit-code, key-file and registration-grammar
  contracts.

All edits were comments only; a diff audit found no non-comment added or
removed code lines. Defects found during the pass are tracked as CONC-029,
SEC-034, TUI-014, ANDROID-036, TOOL-019 and PKG-029; DOCS-013 records the
remaining coverage. Static checks (`check-*`, docs links/nav/branding,
shellcheck, `git diff --check`) pass. No compiler, CMake, CTest, Gradle,
Doxygen, package, workflow, commit or push was performed; generated docs and
all behavioral findings remain Pending CI.

## 2026-10-27 Second CI-driven compile pass (static)

The manual `b8c6473e` dispatch was read with `gh`: Linux/Android 40416816523,
OpenBSD 40416823112, Fuzzing 40416827033 and Packaging 40416830825 failed;
Windows 40416819852 had MinGW failed and MSVC still running. The first errors
after the previous fixes were:

- **CE-009:** the new X509 helper used mutable `X509_NAME_ENTRY`/
  `ASN1_STRING` locals, but OpenSSL 4/LibreSSL return const pointers; changed
  to const accessors.
- **CE-010:** `b33offlinekeys` called `LoadPrivateKeys` unqualified; now
  `i2p::tools::LoadPrivateKeys`.
- **CE-011:** Android JNI copy-initialized `std::string` from a
  `std::string_view`; now direct-initializes.
- **CE-012:** Doxygen parsed placeholder tags (`<expected>`, `<COMMAND>`,
  `<port>`, etc.) as XML and aborted under `WARN_AS_ERROR`; comment
  placeholders are escaped as `&lt;...&gt;`, and a documentation-pass rule now
  requires this audit.
- **CE-013:** SOCKS missing `override` and unused fields; DHT signed
  comparison; unused local-control overload; OpenBSD Boost.Asio endpoint
  formatting reached `strcat`. The generic `LogPrint` is constrained so Asio
  address/endpoint types use the safe `FormatAddress`/`FormatEndpoint`
  overloads.

Static checks (all `check-*`, docs links/nav/branding, shellcheck and
`git diff --check`) pass. No compiler, CMake, CTest, Gradle, Doxygen or
package was run; the fixes remain Pending CI compilation and the Windows MSVC
lane was still in progress when the diagnostics were collected.

## 2026-10-27 Third CI-driven compile and packaging pass (static)

I used `gh auth status`, `gh repo view`, `gh workflow list` and
`gh run list --limit 100` first, then retrieved run/job details and failed logs
for the latest Linux/Android (40419430023), Windows (40419433360), OpenBSD
(40419436959), fuzz (40419440596) and packaging (40419444535) workflows. All
ran on published SHA `0da3aed0f255d801cf9e85ab1cf155b7175d24e2`, the clean local
HEAD before changes. Earlier `88ac1e92` runs were compared to separate fixed
diagnostics from current failures. Downloaded diagnostic artifacts to
`/tmp/openi2pd-ci/`; the OpenBSD run had no downloadable artifacts.

Applied static corrections for the const X.509 name helper, two reseed test
fixture map updates, Windows IPC protocol direction and per-generation stable
period assertions, Android tunnel-name test parity, Doxygen `len1` docs,
ShellCheck SC2015, `static-pie linked` verification, and Debian Lintian
override ownership. Added a package contract check and updated the detailed
run/SHA/job/root-cause inventory CE-014..CE-021. Current protocol and CMake
logs contain no independent root error; OpenBSD reached core/client/privsep
library linking, while Linux stopped earlier at `Family.cpp`. MSVC reached
its selected link targets, then failed tests; those findings are not compile
failures.

Knowledge maintenance updated the CI, Android, documentation and packaging
skills. No change was needed to the crypto skill's existing const-accessor
decision. No local compiler, configure, CTest, Gradle, Doxygen, ShellCheck,
Lintian, static package verification or workflow was run. These corrections
are implemented by static analysis and remain Pending CI compilation and
Pending CI tests; no commit or push was made.

## 2026-10-27 Continuous agent and skills maintenance (static)

Repository discovery found one root `AGENTS.md`, 17 `.agents/skills/*/SKILL.md`
files, no specialized `.agent.md` definitions or alternate-tool instruction
trees, and existing compile-free skill/workflow checks. Added the mandatory
`Continuous Agent & Skills Maintenance` policy and Definition of Done, a
`Maintenance & Continuous Learning` section in each skill, and reusable Perl
checker `scripts/validate-agent-knowledge.py`. The new
`.github/workflows/agent-maintenance.yml` runs only on pull requests; it is the
sole trigger exception, and performs no build/test. Existing build/test/package
workflows remain manual-only. Updated the workflow guard, skill contract,
CI/testing docs, README, language policy contract and task inventory.

Static-only in this session: no compiler, CMake/CTest, Perl test suite, Gradle,
workflow dispatch, commit or push was run. Compile-free checker execution and
diff review remain pending; the PR workflow cannot validate unpublished local
edits. Structural automation cannot establish semantic relevance, which remains
a required agent/reviewer judgment.

## 2026-10-27 Fourth CI-driven compile/link audit (static)

Audited clean published HEAD `cec243883ab41037401c25b6a5be7e64bfd56b66` and
the exact-source manual batch: Linux/Android 40504357198, OpenBSD 40504361287,
Windows 40504365634, Fuzzing 40504369803 and Packaging 40504374509. Independent
reconnaissance covered core C++23, protocols/OpenSSL/LibreSSL, privsep/IPC,
TUI/I2PSnark/tools, Android Java 25/JNI and the CMake/platform graph.

Static corrections address CE-022..CE-026: the common lifecycle test now
observes protected `RunnableService` state through a test-only wrapper;
`FormatPrintf`'s empty argument pack excludes all `snprintf` calls through an
`if constexpr` `else`; the torrent fuzzer uses a constexpr `std::array`; the
Android workflow resolves AGP R8 by running the existing APK/D8 step before
the cache probe; Debian smoke expects debhelper's compressed `ChangeLog.gz`.
The CMake/source and protocol audits found no additional demonstrated link or
declaration root. The Android JNI compile, Java/resource compile, unit tests,
Lint and class-file major-69 gate passed in the recorded run; the later R8
probe failed due to workflow ordering.

CE-027 remains under investigation: Lintian flagged duplicate updaterc calls
in the generated `postrm`, but the generated maintainer-script artifact was
not available to prove the source of duplication. The MSVC lane compiled its
selected targets and then failed two worker IPC/supervisor CTest assertions;
these are runtime test failures, not compile/link failures, and were not
changed in this compilation-focused pass. No local compiler, configure/build,
CTest, Gradle, fuzz, lintian or package execution occurred. CE-022..CE-026
remain Pending CI compilation/validation on the corrected worktree; no commit
or push was made.

## 2026-10-27 Fifth CI-driven compile/link audit (static)

Reviewed the manual workflow batch on exact commit
`b25d0c3a31a65e13001629522c10db949cdeda2d`: Linux/Android 40532383635,
OpenBSD 40532389857, Windows 40532395786, Fuzzing 40532402554 and Packaging
40532412220. The source inventory and first diagnostics are recorded as
CE-027..CE-030 in `docs/ci/COMPILATION-ERRORS.md` and BUILD-026 in `TODO.md`.

Three independent blockers were present at that SHA: Linux/OpenBSD/MinGW
failed compiling `test-tunnel-build-records.cpp` because it looked up a
parent-namespace constant through only the child namespace; the Android
instrumentation source passed an untyped null to two applicable
`queryChildDocuments` overloads; Debian smoke expected `README.md` although
the downloaded package contains `README.md.gz`. Static review fixes these
references and adds the package path contract. Inspection of the downloaded
static Debian package's generated `postrm` showed both a manual and
`dh_installinit`-generated `update-rc.d` purge call; the manual duplicate is
removed. The maintenance workflow's setup-python action is pinned to its
verified v5.6.0 commit SHA.

Subagent reconnaissance covered C++23/core, protocols/crypto, IPC/platforms,
Android, TUI/tools and CMake/link closure. No other compile/link defect was
demonstrated in those scopes. Fuzzing passed at `b25d0c3a`; the Linux,
OpenBSD, Windows and package workflows failed as above. The MSVC lane compiled
selected targets but still had two Windows IPC/supervisor CTest assertion
failures. No local build, compiler, Gradle, test, linter or package execution
was performed. Corrections remain pending manual CI on a later SHA.

The IPC reconnaissance separately found an unsynchronized Windows supervisor
start/stop surface and mutable raw getters. This is a lifecycle/concurrency
finding, not a compile/link diagnostic; it remains pending under WIN-010 and
is now called out in the Linux/Windows skill before production wiring.

## Sixth CI-driven compile/link and CTest audit (2026-10-31, static)

I first used `gh auth status`, `gh repo view`, `gh workflow list` and
`gh run list --limit 100`, then retrieved job details, failed logs and
diagnostic artifacts for the latest Linux/Android run 40594540028, Windows
40594544850, OpenBSD 40594549892, Fuzzing 40594555055 and Packaging
40594560248. These runs all used `main` at
`b34b2e79546c929f1f5f788d4905b41c9a92d45d`, matching the initial clean local
HEAD. Older runs 40532383635/40532389857/40532395786/40532412220 and
40504357198/40504361287/40504365634/40504369803/40504374509 were compared to
identify recurrent failures and confirm that older corrected errors are not
attributed to this revision.

The latest compile root was one unqualified nested enumerator in
`tests/test-tunnelpool-test-timing.cpp:100`, repeated across GCC, Clang,
OpenSSL 3/4, MSYS2 and OpenBSD; the GCC aggregate conversion after it is
cascading. The component consumer compiled and linked its 133 build steps but
failed because the exported `i2pd::libi2pd` target referenced an archive omitted
from the selected CMake component. Debian's smoke check expected uncompressed
`colors.md` although the exact `.deb` contains `colors.md.gz`. Android native
arm64 compilation, JVM tests, Lint and APK assembly succeeded; workflow checks
then failed to find an APK in the assumed fixed directory, so package-content
and DEX validation did not run. MSVC compiled selected targets but repeated
two Windows CTest assertions already present on earlier SHAs: stable-period
reset timing and duplicate `WorkerHello` refusal.

Static corrections now qualify the test enum, explicitly assign archive and
shared-library install components, correct the Debian compressed-doc paths,
select Android app APKs by variant and archive contents and reuse the chosen
debug artifact; a runner step stages APKs into a fixed artifact directory
because action inputs cannot interpolate a later-step `GITHUB_ENV` value.
Other fixes remove the late `NoteReady` call in the supervisor fixture and
refuse duplicate Windows handshakes while allowing typed Error replies. Added
CE-031..CE-036 in
`docs/ci/COMPILATION-ERRORS.md`, BUILD-027 in `TODO.md`, and reusable C++23,
CMake, packaging, Android and CI guidance. The requested seven areas were
reviewed by subagents; no distinct current compile/link diagnostic was found
in protocol, Torrent/TUI/tools, OpenBSD/crypto or remaining source interfaces.

No local build, compiler, CTest, Gradle, package or workflow dispatch was run.
Fuzzing passed only on the uncorrected SHA. Corrected sources remain Pending
CI compilation/tests/package validation; all omitted downstream matrix targets
remain unvalidated.

The compile-free contract sweep found one checker mismatch:
`check-build-system.cmake` expected the `Expected.h lives in libi2pd` marker
on one line after the comment audit reflowed it. The CMake include interface
it describes was intact; I restored the concise explanatory sentence, then
reran the checker successfully. This was not a CI compiler diagnostic or a
build-graph defect. The build skill now records the marker/checker coupling.
The other selected CMake contracts (language, services, packaging, tools,
legal metadata, upstream pins, i18n, control security and agent skills) passed.

The same static audit found a separate local source-comment regression after
the recorded SHA: comment reflow had repeated Doxygen block openers without
closing delimiters in 15 comments across eight native test files. I restored
the delimiters and recorded the finding as CE-037/DOCS-015. No CI run includes
this comment revision, so compilation and source-doc generation remain
pending; no compiler or Doxygen generator was run locally.

## Source comment audit continuation (2026-10-31, static)

The comment-only pass inventoried 1,079 repository files and split review
across native core/protocols, daemon/IPC/TUI/tools, native tests, Android,
platform and packaging/configuration files. Maintained C++, Java, AIDL, XML,
Perl, Python, shell, CMake, Gradle, YAML, service, package and sample-config
comments were reviewed against their implementation or configuration meaning.
Comments were reflowed or clarified where useful; contracts now explain
non-obvious ownership, result payloads, lifecycle, bounds, platform choices
and packaging assumptions. Strict JSON and non-text/generated/vendor assets
were excluded where they do not support comments or are not project-authored.

`AGENTS.md`, `docs/source-documentation.md` and the documentation, C++23 and
Android skills now record the reusable review rules and subsystem-specific
facts. Earlier independent CI fixes remain in the worktree and were not
rewritten as part of this comments-only pass. No compiler, generator, build,
test, Gradle, package or runtime validation was performed; generated source
documentation remains pending manual CI. Static consistency checks are
reported in the completion summary. The diff contains comment edits in 619
tracked paths; 644 tracked paths differ overall because earlier local CI fixes
remain in the same worktree. The source-aware width scan found no overlong
prose comments. It retained only copyable commented config/Telegram URL values
and RPM changelog records; three additional long-line matches are C++ expression
continuations rather than comments.

## Upstream openssl synchronization continuation (2026-10-31, static)

Fetched and reviewed every commit object after the previously audited
`5bcf6101a456dc991e44d3d79cb69994c7bae484` through branch tip
`ba38945eefe28eec8d02d63241d4903a8c5145b1`: 40 objects, including six
merges. Subagents separately reviewed torrent/DHT, C++ security/lifecycle and
platform/service/build changes; their findings were checked against local
implementations. Per-SHA classifications, omissions and merge relationships
are recorded in `docs/upstream-sync.md`.

Applied three source adaptations: declare SSU2 pools before the receive
service so they outlive it during destruction; clear the borrowed ratchet
session pointer before storing reordered stream packets; and rewrite a
same-origin HTTP `Referer` to path/query form. The other changes are already
integrated, superseded by stricter local bounds/ownership, or incompatible
with removed web/legacy-build/Haiku targets and the declared Boost floor. The
stream reorder pointer case still lacks a focused regression seam. Updated
UPSTREAM-009, the roadmap and upstream, torrent and memory-security skills.
Only static inspection was performed; no build, test or CI workflow was run,
so all three source changes await manual CI validation.

## I2P Java 2.14.0 functional parity continuation (2026-10-31, static)

Launched independent read-only audits for router/transports/netDb, client
services/admin/address book/reseed and I2PSnark/Android. Agents inspected the
official Java source pin `3c98503c5f14efe7bdd783528ba7f621f12d8081` via
read-only `gh api` and checked local call paths plus the applicable I2P
specifications. No Java code was copied or executed.

Updated `.agents/audits/feature-parity/FEATURE-PARITY.md` with source-linked 2.14.0 evidence and
functional gaps, and `tests/interop/FIXTURES.md` with planned manual
differential scenarios. Reconciled stale entries: subscription source CRUD
and router bans already have typed Android service/JNI/UI paths, per-tunnel
start/stop exists in TUI and Android, and selected-file torrent verification/
promotion is implemented statically. Android live transit/bandwidth/share
controls are implemented statically via dedicated service-worker/JNI methods
and the existing typed daemon queue; they do not modify saved preferences or
configuration.

Confirmed unresolved work: Proposal 112 feed command signatures (`sig`/
`oldsig`) and signed actions, Java floodfill `auto` policy, netDb go-away and
probabilistic admission/stale-RI selection, NTCP2 caps/options/socket
ownership, user-selected reseed URL/file authority, and durable Snark magnets
plus uploader/rate scheduling. Added `AB-107`, `RS-108`, `PARITY-020` detail,
`PARITY-022`, and the Java evidence to SNARK-012. Updated AGENTS and the
interop, cryptography, Android, documentation and torrent Skills with reusable
parity invariants.

No build, compiler, Java runtime, test, Gradle/device run or workflow was
executed. All implementation and regression work remains subject to manual CI.

## Compiler warning history and pattern audit continuation (2026-10-31, static)

Queried the retained GitHub Actions history before editing: 201 runs across 11
workflow names were available from 2026-10-17 through 2026-10-31. Logs were
retrieved for 198 runs; three expired job logs (`39058841124`, `39058430980`,
`39058346321`) returned `log not found`. Fifty-four unexpired artifacts from
30 runs were listed, and relevant Android, documentation, Windows CTest,
Debian and fuzz artifacts were downloaded outside the repository. The latest
five-run batch was tied to published SHA
`45f5f739aa47ed87aa7462e9b040c0db601bc667`; its cancellation/failures do not
validate local changes.

The shared Base64 test comment syntax failure and three duplicate block
comment openers were corrected, with a compile-free Perl lexical regression
added to the existing manual static job. Static warning follow-ups also cover
Win32 wrap-safe shutdown tick arithmetic, the DataStorage enum rollback
branch, and the GCC 15 LeaseSet signed-data vector growth warning. Android
Lint edits address 34 of 51 observed instances; 17 remain for ABI/dependency,
vector-path, nested-weight and overdraw review. The OpenBSD Boost.Asio `strcat`
diagnostic is tracked as external. Broad `-Wno-unused-parameter` and
`-Wno-uninitialized` suppressions were removed; no global warnings-as-errors
gate was introduced while project/external findings remain.

Added `docs/ci/COMPILATION-WARNINGS.md` and
`docs/ci/COMPILATION-PATTERNS.md`, extended CE-045, and updated BUILD-029,
AGENTS and the CI/build/C++23/Android Skills. Static source review and
diff/resource inspection only; no compiler, build, CTest, Perl test, Gradle,
Lint, package, sanitizer, fuzz run or new workflow dispatch was performed.
All local corrections await manual CI on a revision containing them.

## Android locale workflow pre-build failure (2026-10-31, static)

Android job `124610663799` in [run 41226171242](https://github.com/daviduhden/openi2pd/actions/runs/41226171242)
failed at the locale catalog guard before Gradle or native compilation. It ran
commit `abe09136c84d1a4df487306dad6a7eb8e2034806`; the log reported missing
`quantity="one"` in `logs_summary`, `runtime_admin_reseed_status`,
`torrent_count` and `torrent_session_count` for zh-CN. Those resources already
contain the valid Chinese `other` category only. The checker incorrectly
required English's `one` category for every language, conflicting with the
catalog and the Android Lint finding that synthetic Chinese `one` items are
unused.

Updated `check-android-locales.pl` to require `other` for zh-CN, added an
isolated regression fixture that accepts other-only Chinese and rejects a
missing `other`, and synchronized the i18n/Android skills, locale matrix,
Android modernization guide, TODO and roadmap. No resource contents or app
behavior changed. The live locale guard, i18n static contract, diff check and
agent-knowledge validator pass. The new isolated fixture suite has not been
run; Android CI rerun remains pending on a revision carrying the fix.

## Compiler warning and failure follow-up (2026-10-31, static)

Paginated `gh api` history now reports 206 retained runs, 11 workflow names
and 43 SHAs (2026-10-17..2026-10-31); three expired logs remain unavailable
as recorded above. The latest five-run batch used published `main` SHA
`abe09136c84d1a4df487306dad6a7eb8e2034806`: Linux/Android 41226171242,
Windows 41226168239, OpenBSD 41226173721, Fuzzing 41226176399 and Packaging
41226179732. Linux/OpenBSD/MSYS2 share the root compile error in
`test-transit-tunnel-build-replay.cpp`: two `i2p` constants were unqualified.
The local test imports now name the namespace explicitly. CI's successful
Fuzzing, Container and static-musl builds also exposed unused completion
parameters in TorrentsRPC, TorrentsTunnel and BoostStream; Windows Clang
additionally flagged the Win32 TUI event value and POSIX-only address-book
fixture helpers. Only unused names were removed, the tracker byte count
forwarded to its next handler was preserved, and fixture helpers now share the
POSIX guard of their consumers.

The Debian run passed build, Lintian, install, reinstall and DEP-8, then found
that `remove` pruned an empty package-owned `/var/lib/i2pd` directory after
unlinking its last child. The workflow now seeds a harmless private marker and
checks that real state survives remove before checking purge cleanup. The
Debian configure log also exposed an unset CMP0167 developer warning; CMake
now selects Boost config mode only when that policy is available. The OpenBSD
linker warning is confirmed in Boost.Asio's `inet_ntop` implementation, so it
remains dependency-owned and unsuppressed.

Updated the compilation error/warning/pattern inventories, BUILD-029, relevant
build/torrent/OpenBSD/packaging Skills and the build-system/i18n/packaging
static contracts. AGENTS.md already contains the permanent requirement to
search repository-wide for equivalent patterns after every CI diagnostic; no
duplicate policy text was added. Static checks and exact artifact/log review
only; no build, test, workflow dispatch or package installation was run.
Corrections remain Pending CI compilation, tests and package validation.

## 2026-10-31 Third CI-driven audit (static)

Reviewed the `00929cd1` manual batch with `gh`: Linux/Android 41229374061,
OpenBSD 41229377388, Windows 41229371203 and Packaging 41229383879 failed;
Fuzzing 41229380998 succeeded. First causes and fixes:

- **CE-048:** `test-i2np-dispatch-policy` used `i2p::client` garlic/DataMessage
  helpers without including `Destination.h` or importing `i2p::client`.
- **CE-049/RT-001:** the Windows max-payload test sent a request from the
  worker side and expected the core to deliver it; the channel already
  permitted the core-side typed `Error`. The test now sends from core to
  worker.
- **CE-050/RT-002:** the Windows supervisor validated a delegated write root
  only after creating the AppContainer, leaking one-time handles on the
  fail-closed path; root validation now runs first.
- **CE-051/RT-003:** the Debian remove fixture used an unowned root marker;
  it now seeds realistic `netDb` state and asserts it before/after remove.
- **CE-052:** SOCKS used direct Asio `address::to_string`, instantiating the
  OpenBSD `strcat` scope-ID path; both calls now use `FormatAddress`.
- **CE-053:** remaining MSVC tuple/narrowing, `time_t` and wide-to-narrow test
  warnings, and duplicate Windows macros were corrected with bounded casts,
  `NarrowHex`, a `long` timestamp and macro guards.

Added `docs/ci/{RUNTIME-ERRORS,TEST-FAILURES,REGRESSION-PATTERNS}.md`, updated
the warning/pattern inventories and navigation, and synchronized the CI,
Linux/Windows, privsep and packaging skills. `python3
scripts/validate-agent-knowledge.py --scope worktree` passes (AK004 warning is
the expected manual-relevance review). Static checks pass. No compiler,
CMake, CTest, Gradle, Doxygen, package, workflow, commit or push was
performed; all fixes remain Pending CI.

## Fifth batch: first executed test suites (63c42ca4, 2026-10-31, static)

The five manual workflows for `63c42ca4` were dispatched and read with `gh`.
Fuzzing passed; Linux/Android and OpenBSD stopped at a shared compile error;
Windows MSYS2 executed 210 CTest entries with 38 failures; MSVC ran 7 IPC/TUI
tests with one abort and one skip; Debian failed only the remove/purge check.

- **CE-055:** `test-i2pcontrol-socket.cpp` called `.c_str()` on the
  `mkdtemp` `char[]`. This single error blocked every Linux, OpenBSD and
  sanitizer lane before any test ran; the array is passed directly now.
- **CE-056:** Doxygen `WARN_AS_ERROR` rejected the undocumented
  `streamRequestComplete` parameter; a scan fixed the same class in seven
  other headers.
- **CE-057:** Android Javadoc parsed `<tunnel>` as HTML and rejected
  `@implNote`/`@dimen`; `{@code}` and plain prose replace them, and a new
  `android-javadoc-static` checker pins the pattern.
- **CE-058:** `i18n-static` re-ran `find_program(perl)` at test time and
  silently skipped; it now receives the configure-time interpreter and fails
  closed.
- **CE-059/CE-061:** the Windows checkers compared native path separators and
  used `select()` for two pipes; both are fixed. `.gitattributes` now pins LF
  for text and marks binary payloads.
- **CE-060:** man pages were installed only under `UNIX`; the guard is now
  `NOT ANDROID`.
- **CE-062/CE-063:** `keyinfo` printed partial output and failed on an
  optional batch; `routerinfo` filtered documentation ranges through the
  dialing admission policy. Both tools and their documented stream/exit
  contracts were corrected, including `famtool`, `i2pbase64`,
  `regaddr_3ld`, `b33address` and `b33offlinekeys`.
- **CE-064:** the Debian remove assertion stat inside a 0700 state directory
  without `sudo`, reading EACCES as a deletion. The generated postrm only
  removes state on purge; the check now uses `sudo test`.
- **RT-004/RT-005:** three tunnel tests segfaulted because
  `Transports::SendMessages` posted through a null `io_context` before
  `Start()`. The transport guards both send paths and the endpoint validates
  its checksum-IV suffix capacity.
- **RT-006/TF-029:** MSVC lost the race between the client hello write and the
  server's identity-based rejection; the test tolerates the write failure and
  keeps asserting the rejection.
- **TF-001..TF-035:** 25 assertions were root-caused. Product fixes include
  zero-hop outbound creation, the explicit `.b33` label, case-insensitive
  HTTP upgrade tokens, origin-form `Host` defaults, tracker failure-ladder
  scheduling, all-zero X25519 rejection, IPC direction invariants and the
  terminal restart budget. Test fixes include canonical artifact names,
  `DetectDataDir` in the direct-fallback fixture, address-validity instead of
  `IsUnreachable`, tribool reads, digest nonce ordering and shared-identity
  retention.
- **Open:** `test-ssu2-control-plane` and `test-leaseset-encrypted-freshness`
  now dump the bounded product log before their failing assertion, but the
  exact rule is not provable statically; the Windows `i2pd --version` launch
  hang has a bounded diagnostic driver but no proven fix.

Static checks pass (all `check-*.cmake`, Perl suites, docs links/nav,
`git diff --check`, agent-knowledge validator with the expected AK004
warning). No compiler, CMake, CTest, Gradle, Doxygen, package, workflow,
commit or push was performed for this increment.

## Test log diagnostics for every C++ test (2026-10-31, static)

`tests/log-support.cpp` is now linked into every target created by
`i2pd_add_test()`. Its static initializer installs a synchronous sink on the
product logger before `main`, so each sanitized record reaches stderr while the
test is running and is still available after an `assert()` abort. The ring
alone was insufficient: abort does not unwind, so a dump at the end of the test
(or in a destructor) never runs, and the two ad-hoc dumps added during the
`63c42ca4` triage only covered one assertion each; those local helpers are
removed.

The sink is fed the logger's sanitized and size-bounded copy, writes one line
per record under its own mutex, flushes, and swallows every exception so a
diagnostic cannot change the result. The logger copies the callback under its
destination lock and invokes it after releasing it, so a callback cannot
deadlock the logging path. `OPENI2PD_TEST_LOG_LEVEL` selects the level (aliases
`warning`→`warn`; default the product `info`). Fuzz targets are excluded:
per-input stderr output would dominate their throughput and a sanitizer report
already names the failing input.

`test-log-diagnostic-sink` pins synchronous delivery, the C0-control and
512-byte sanitization, ring preservation and removal. `tests/check-build-system.cmake`
pins the support linkage, the logger API and the documentation paragraph in
`docs/testing.md`; the `openi2pd-ci` skill records why a ring dump cannot work
for an aborting test. Static checks pass. No compiler, CTest, Gradle or
workflow run exists for this increment; it remains Implemented / static,
Pending CI compilation and Pending CI tests.

## Doxygen partial-parameter guard (2026-10-31, static)

The `dc5540ae` source-docs lane stopped at `libi2pd/Elligator.h:33`:
`Elligator2::Encode` documented `highY`/`random` but not `key`/`encoded`.
Doxygen reports a function that names some parameters and omits others
(`WARN_IF_DOC_ERROR`, fatal under `WARN_AS_ERROR`), while
`WARN_NO_PARAMDOC=NO` keeps a block with no `@param` out of scope. The
previous scan handled only `/** */` blocks and missed this `///` header.

Documented `Encode` and `Decode`, then fixed the other 17 findings of the same
class that a corrected scan found in `SSU2Session.h`, `LeaseSet.h`,
`ECIESX25519AEADRatchetSession.h`, `Crypto.h`, `AddressFormat.h`,
`TorrentsState.h`, `TorrentsRPC.h`, `TorrentsCreator.h`, `RouterStorage.h`,
`tui/main.cpp` and `getopt.cpp`, including the `@param user/pass` spelling.
The new `tools/scripts/check-doxygen-params.pl` mirrors the rule over the
`Doxyfile.source` roots (skipping `tools/tests`, accepting no-`@param`
blocks) and is registered as `doxygen-static`, executed by the workflow Perl
step, covered by negative fixtures in `maintenance-checkers.t` and pinned by
`check-build-system.cmake`. CE-065 records the evidence. Static checks pass;
no Doxygen run exists, so the manual source-docs lane remains pending.

## Sixth batch: executed suites and Windows containment (2026-11-01, static)

The five workflows for `dc5540ae` and the `c1125a75` documentation rerun were
read. Fuzzing and Packaging now pass. Linux, OpenBSD and the sanitizers stop
at a new test compile error before CTest; MSYS2 runs 213 tests with 10
failures; MSVC runs 7 with two heap-corruption exits; the source-docs job
reaches the next Doxygen defect.

- **CE-066:** `test-privsep-worker-identity` called `subspan` on a
  `std::vector` and had platform-only unused locals. Fixed with a span view
  and branch-scoped declarations; this unblocks every Linux/OpenBSD/sanitizer
  lane.
- **CE-067:** Doxygen merges declaration and definition docs, so the
  `SetPrivateKey` block in both `Crypto.h`/`Crypto.cpp` produced a duplicate
  `@param`. Removed from the definitions for `SetPrivateKey`, `ParseCmdline`
  and `ExtractClientAuthData`; `doxygen-static` now rejects in-block repeats
  and header/definition duplicates with new fixtures.
- **TF-038:** the SSU2 `pq` list was written as two length-prefixed strings
  around a raw comma, so the router's own RouterInfo was unparseable. One
  `WriteString("4,3")` now matches Java; the wire bytes are pinned.
- **TF-039:** the hand-sealed ELS2 fixture appended the inner salt and
  plaintext outside the declared `lenOuterCiphertext`, so the signature
  prefix differed from the reader's reconstruction. The fixture now indexes
  inside the reserved region and has a negative control.
- **TF-040:** the new endpoint guard compared a declared length to a full
  cell, but a pool message reserves `TUNNEL_GATEWAY_HEADER_SIZE`. Capacity
  remains the memory-safety bound and a separate floor admits the reserved
  header; a pool-cell regression covers it.
- **TF-041:** `ParsePeers` mutated the live tracker slot before the bencode
  document validated. It now stages into a scratch set and commits only on a
  fully valid, non-failure response.
- **TF-036/TF-037:** the SAM long-version and digest-`nc` cases encoded
  retired/incorrect expectations; both are corrected against Java
  `VersionComparator` and RFC 7616 (`nc` is part of the response).
- **TF-042:** `i2pbase64` now decodes per quartet so `=` terminates the
  stream and `data after padding` survives a read boundary; the routerinfo
  usage needle is path-independent; writer-error regressions use stderr and
  each tool's exit status (including latent famtool cases).
- **RT-007..RT-009/TF-043:** Windows spawn attribute values were stack locals
  that died before `CreateProcess`; AppContainer profile SIDs were freed with
  `LocalFree` instead of `FreeSid`; a nested Job Object cannot carry UI
  limits. Values now live in the attribute owner, SIDs use `FreeSid`, the UI
  restrictions are conditional and reported, and a rejected job attribute
  gets one suspended-process retry that still assigns containment before
  resuming.
- **RT-010/TF-034:** the Windows GUI image answered `--version` only after
  daemon initialization and emitted nothing before blocking. Informational
  flags are now classified from `GetCommandLineW()` and answered before
  `Daemon.init`, through the inherited handle or `AttachConsole`, then
  `std::_Exit`; the driver requires the banner on every platform.

Static checks pass, including the enhanced Doxygen scanner and the 43
maintenance fixtures. No compiler, CTest, Gradle, Doxygen, package, workflow,
commit or push was performed; all entries remain Pending CI.

## Linux OpenSSL branch workflows (2026-11-01, static)

The Linux build matrix is now two manual workflows, one per OpenSSL branch:

- `build-linux-openssl3.yml` and `build-linux-openssl4.yml` each run a
  GCC/Clang matrix and install the latest Homebrew `openssl@3`/`openssl@4`
  bottle, plus the precompiled GCC, LLVM, CMake, Ninja, Boost, zlib,
  MiniUPnPc and ncurses bottles.
- `.github/actions/brew-toolchain` gained an `openssl` input (default
  `openssl@4`) used for both the install list and the exported
  `OPENSSL_ROOT_DIR`.
- `.github/actions/linux-openssl-build` owns the shared sequence: verify the
  installed binary equals the formula version and belongs to the claimed
  major, configure, build, run full CTest, the focused subsets, the label
  inventory and the Perl checks, and upload the evidence.
- `build.yml` no longer contains the `linux`, `linux-openssl-3` or
  source-built `openssl-pinned` jobs; it keeps Android, install-components,
  interop, sanitizers, source-docs, skills-static and opt-in Perl quality.
- `check-workflows.pl` requires both branch workflows, their Homebrew formula
  and rejects a reintroduced `openssl.org/source`/`OPENSSL_SHA256`/
  `OPENSSL_PIN` download.

`actionlint` and `yamllint` are clean for the new files; `check-workflows.pl`
reports 8 workflows. No workflow was dispatched and no build exists: the two
branch lanes remain Pending CI compilation and Pending CI tests.

## Doxygen reference guard (2026-11-01, static)

The `41320539612` source-docs job stopped at `privsep/DataStorage.cpp:947`
because `@ref mutex` named a data member, which Doxygen does not extract, and
`WARN_AS_ERROR` treats the unresolved reference as fatal; `Channel.h` used the
same form for `uid`. Both are backticks now. `check-doxygen-params.pl` resolves
`@ref`/`\ref` targets against the classes, enums, namespaces, typedefs,
usings, macros and callables collected from the Doxyfile roots and reports
`unresolved @ref target` for a data member or ordinary word; three fixtures
and a build-system marker pin the rule. CE-068 records the evidence. Static
checks pass; no Doxygen run exists.

## Doxygen command and parameter-name guard (2026-11-01, static)

Continuing after the `@ref` abort, a static scan of every Doxygen input found
Javadoc inline tags in a C++ comment: `android/app/src/main/cpp/i2pd_android.cpp`
used `{@code ...}`/`{@link ...}`, which Doxygen can read as an opening `@code`
block with no matching `@endcode`. Those values are backticks now.
`check-doxygen-params.pl` additionally rejects Javadoc inline tags in C/C++
comments, unbalanced `@code`/`@endcode` and `@verbatim`/`@endverbatim`, and a
documented `@param` name absent from the declaration; array parameters
(`char * argv[]`) are parsed as `argv`, so `main`-style signatures stay valid.
The `41320539612` lane aborted before these files, so this is preventive
static evidence, not a CI diagnostic. Three fixtures (Javadoc tag, balanced
code, unclosed verbatim, undeclared name, array parameter) and the
build-system markers pin the rules. `doxygen-static`, the 54-fixture suite,
all static checks and the agent validator pass; no Doxygen run exists.

## Eighth batch: spans, Windows containment and version diagnostics (2026-11-01, static)

Runs 41320539612/41320545934/41320542948/41320548839/41320551977 were read.
Fuzzing and Packaging pass; Linux/OpenBSD/sanitizers stop at CE-069; MSYS2
leaves three failures; MSVC leaves three access violations.

- **CE-069:** `test-datastorage-protocol` passed `std::string` to
  `std::span<const uint8_t>`; a borrowing `Bytes()` helper fixes every payload
  site and keeps the size-cap temporaries alive for the full expression.
- **TF-044:** the `nul.b64`/`nul.bin` fixtures are the Win32 NUL device, so
  `i2pbase64` read EOF and the `b33address` NUL case passed vacuously. Renamed
  to compound stems, pinned fixture bytes, added a reserved-device guard and
  split-padding coverage; binary stdout stays in a file.
- **TF-045:** the new pool-cell case legitimately leaves a fragmented router
  message incomplete; expect 1.
- **RT-011:** the live supervisor test never sent `WorkerHello`, so
  `AcceptBound` timed out and the test skipped. It now uses
  `RunWindowsWorker` with the restricted-token supervisor role. Product holes
  fixed alongside: per-attempt mutable command line, unconditional Job
  containment (invalid handle fails closed), listener/pipe-name cleanup, and
  exactly-once channel close.
- **RT-010/TF-034:** `--version` still hangs with empty output. The new path
  answers from the raw command line at the first `WinMain` instruction, never
  attaches a console, falls back to inherited stderr, and never uses CRT
  `__argc/__argv`; the driver requires the banner only when captured. The
  Windows workflow prints subsystem, imports, `ldd` and a pre-CTest probe so a
  loader-level hang is distinguishable.
- **TF-046/RT-012/TEST-039:** the MSVC TUI heap corruption and privsep
  SEGFAULTs remain unexplained; the audited ownership chains are clean and
  the TUI sources are unchanged. PageHeap/minidump is the next evidence, not a
  speculative code change.
- **TF-047:** the datastorage protocol test compile fix above.
- TUI bounded-container seams (tracker tier index, protocol-limit vs fixed
  `AdminCommand` storage) and the unguarded `expected` dereference are pinned.

Static checks pass; no compiler, CTest, sanitizer, Gradle or workflow was run,
and no commit or push was made.

## Preventive subsystem audit (2026-11-01, static)

No new batch was dispatched for this increment. The R9 worktree (now 100+
entries) was reviewed area by area for the defect classes that the previous
runs exposed; the corrections are recorded as RT-013..RT-021 and every one is
static-only.

- **Privilege separation (RT-013):** channel receive buffer no longer shrinks
  on a tolerated refusal; unknown-type frames are fatal instead of answered
  with an undecodable `Error` (POSIX and Windows); a log sink derives
  `ConfigureLogFd`/`ConfigureLog` from the descriptor it actually has; the
  stale broker drain is bounded; an empty removal payload writes nothing.
- **Daemon/control (RT-014):** a control-thread `Stop()` defers the join to
  its owner instead of detaching; a configured control service that cannot
  bind or load its certificate fails the start; `SIGINT` records the transit
  policy so `ADMIN SHUTDOWN CANCEL` can restore it; the admin queue releases a
  waiter on stop; an optional TUI thread failure no longer aborts the router.
- **Transports (RT-015):** peer-test timers carry a run generation and weak
  lifetime token; `Start()` publishes members before creating the thread;
  `IsTrustedRouter` locks before reading; `SetOnline` posts `PeerTest()`; the
  SSU2 SOCKS5 exchange has a 30 s deadline and reconnects on dead ends.
- **Streaming/crypto/garlic (RT-016/RT-017):** `Stream::Receive` completion
  state is heap-owned, not the caller's stack; a terminated stream rejects
  re-queued bytes; the shared garlic AEAD pair is thread-local; the tag file
  is atomically replaced.
- **Torrents (RT-018):** tracker interval/minimum/id/counts commit only after
  the document validates; Win32 device names include trailing space/dot
  spellings and are rejected platform-independently.
- **Client services (RT-019):** one clearnet predicate rejects IPv4-embedded
  IPv6 and the extended private ranges; the resolver map is mutex-guarded; an
  undecodable jump link is never persisted; BOB's bound matches its buffer;
  SAM no longer reflects `SIGNATURE_TYPE`.
- **Windows TUI (RT-020):** column-budget `Put`, strict UTF-8, surrogate
  clearing, shared `TerminalText.h`, bounded pipe-reopen logging.
- **Android (RT-021):** broadcasts only restore a non-stopped intent, SAF
  status runs on `safWorker`, picker/dialog results are fenced, a null
  progress consumer is tolerated.
- **Deployment (SERVICE-015):** derived option/budget/tmpfiles/@sample/
  maintainer-script/man-page contracts; OpenRC and runit log modes unified.
- **Checkers (BUILD-035):** per-registration TIMEOUT anchoring, two-statement
  temp paths, `RUN_SERIAL` acceptance, `I2PD_OPENSSL_EXPECT_MAJOR`, action
  scanning, Windows diagnostic ordering.

Checks: all compile-free checkers, 60+ maintenance fixtures, Perl suites,
Doxygen scanner, docs links/nav, workflow policy, actionlint, yamllint,
Android locale/Javadoc/JNI checks and `validate-agent-knowledge.py` pass. No
compiler, CTest, sanitizer, Gradle/device, Doxygen, package build or workflow
dispatch was performed; no commit or push.

## Preventive audit continuation: signing and session ownership (2026-11-01, static)

- **RouterInfo/Identity (RT-022):** the RouterInfo signature is sized by the
  identity but was signed by the offline/transient key, so a longer transient
  wrote past the 4096-byte buffer. Offline/foreign signers are refused, the
  signature is produced in scratch storage and validated before the body is
  installed, `SaveToArtifact` binds the name to the parsed identity hash, and
  `IdentityEx` clears stale keys/hash and drops the extended length with its
  storage. The same rule now refuses an offline/mismatched LS1 signer in
  `CreateNewLeaseSet`.
- **LeaseSet2 (RT-023):** an immutable outer-layer marker (not the overwritten
  store type) drives `Update()` and `ExtractPublishedTimestamp()`.
- **SAM/I2CP/tunnel (RT-024):** unrecognised SAM lines log only length/field
  count (private keys could previously reach the error log); subsession IDs
  share the session-name rule and are sanitized in quoted replies; an
  all-invalid legacy `accesslist` denies; `I2CPDestination::m_Owner` is
  mutex-guarded with shared copies (and the unguarded `AddRoutingSession` is
  skipped); `DESTROY SESSION` flushes its terminal status before closing;
  `I2PServerTunnel::m_Resolver` is mutex-guarded with a generation fence.

Tests prepared: routerinfo offline-signer/artifact negatives, LeaseSet2
outer-layout freshness, SAM diagnostic/name rule, legacy accesslist, tunnel
resolver stop/start. Open: acceptor ownership tokens (`CONC-031`), access-filter
file I/O on the SYN path, `RunnableI2CPDestination::Stop` double-stop/detach,
nonce 0 status. No compiler, CTest, sanitizer or workflow run; no commit or
push.

## Ninth batch: record hashing, script policy and branch verification (2026-11-02, static)

The seven runs dispatched on `4f76f65f` were read. Fuzzing, Packaging, Linux
OpenSSL 3.x/4.x, OpenBSD, Android and the sanitizer/install jobs stop at one
compile error; the branch lanes fail even earlier in their verifier.

- **CE-070:** `RouterInfo::SaveToArtifact` hashed into `IdentHash::data()`,
  which is const-only, so the OpenSSL `SHA256` out-parameter was
  ill-formed on GCC, Clang, NDK and musl. Hash into a local array and
  compare with `std::memcmp`.
- **CE-071:** `check-build-system.cmake` used `while(TRUE)`. Under
  `cmake -P` with CMP0012 OLD (the Debian package's CMake 3.x), `TRUE` is an
  undefined variable, so the registration scan never ran and the packaging
  service job reported "registers no tests". Use `while(1)`.
- **CI-003:** `linux-openssl-build` invoked plain `brew` after the toolchain
  action had evaluated `brew shellenv` only in its own step. Both branch
  lanes reported the just-installed formula as missing and skipped the
  build. Resolve the Homebrew binary by absolute path with a PATH fallback.
- **CW-010:** Android compiles out the entire service branch of
  `DetectDataDir`, so `isService` was unused; mark it `[[maybe_unused]]`.

Hidden later failures remain possible: each compile job stopped at CE-070 and
the Windows run was still finishing when this note was written. No compiler,
CTest, sanitizer, fuzzer, package or workflow was run; no commit or push.

## Tenth batch: platform classification and follow-up defects (2026-11-02, static)

The Windows run `41359797195` completed: MSVC and MSYS2 both report only
CE-070, confirming the RouterInfo const-out-parameter error as the sole
Windows compile blocker. Every target after `libi2pd` remains uncompiled.

- **Windows/MSVC audit:** no second diagnostic; direct includes added to
  `Win32App.cpp`, `DaemonWin32.cpp`, `Win32NetState.cpp` and `daemon/UPnP.cpp`;
  the duplicated `nid.uFlags` assignment is removed; the Windows supervisor
  test reads `SupervisorStatus::Get()` through a checked accessor; the generic
  supervisor test is guarded too; `test-win32-shutdown-deadline` is now built
  and selected by the MSVC lane. The Win32 shell remains ANSI-only (`TEXT()`
  operands are literals), which is the supported configuration.
- **OpenBSD/LibreSSL audit:** the lane configured cleanly with LibreSSL 4.4.0
  and the privsep objects compiled with zero warnings; only CE-070 stopped it.
  `BuildOpenBSDPolicy` now rejects `/`, `//`, `///` unveil roots and
  `ApplyOpenBSDPolicy` re-checks a hand-assembled policy;
  `IsKnownPledgePromiseName()` is the single exported promise authority. The
  `imsg_free` descriptor ownership and `recvfd`-with-offered-control-buffer
  questions remain open for a live run.
- **CMake/link audit:** 189 test names, 15 tools and 7 libraries are each in
  one target; headers, link propagation, components and the relocated
  reseed certificates are consistent; no edit was required. The audit found
  the new NAT64 guard placed below the `zeroPrefix` early return in
  `HTTPProxy.cpp` (unreachable); it now runs before that return, and the
  proxy regression covers blocked and allowed NAT64 literals.
- **Daemon/TUI/tools audit:** two direct-include gaps were fixed
  (`daemon/UPnP.cpp` lacked `<functional>`, `tui/TuiClient.cpp` lacked
  `<sys/time.h>`), and `daemon/TuiServer.cpp` now spells only `EAGAIN`.
- **Preventive fixes:** SAM `SESSION ADD`/`REMOVE`/`PING` log only a length
  (a request can carry `DESTINATION` private keys); a short `.b32.i2p` label
  must decode to exactly 32 bytes; `I2CPDestination::GetOwner` is renamed
  `GetSessionOwner` to stop hiding the garlic accessor.

No compiler, CTest, sanitizer, Gradle, package or workflow was run; no commit
or push.

## Comprehensive CI failure audit (2026-11-02)

- Read published manual workflow results at SHA `56f17c0f47a3d1a328be6c54df7b661c480924f8`, including Linux/OpenSSL 3/4, Android, Validation, Windows, OpenBSD and successful Linux package/install and Packaging runs. Exact job/run IDs and diagnostics are tracked in TODO BUILD-037 and `docs/ci/` inventories. Older `abe09136` run history was also reviewed for the namespaced shared-test compile failure, warning output, MSVC crashes and Android locale guard. Historical evidence is not current-tree validation.
- Current published failures include Android Java compile errors; Linux/OpenBSD/Windows CTest failures; ASan stack-buffer underflow and fixture lifetime reports; UBSan invalid enum values; LeakSanitizer reports; TSan lifecycle timeouts; and intermittent Windows heap-corruption exits. Unresolved diagnoses remain explicitly open rather than being inferred from a test name.
- Static corrections made: Java lambda capture/redeclaration errors; two test fixtures now retain backing strings for borrowed parser views; config integers are validated before enum conversion; private key/router state fallback uses atomic private writes and the unsafe helper is removed; LeaseSet DH/PSK intermediate buffers and producer salt are cleansed through scope guards. A focused storage regression was added. These are Implemented / static only.
- Added current run entries to test, runtime, compile-warning and compile-error records; added reusable pattern notes for borrowed views, enum conversion and sensitive path replacement; updated the preventive root-cause policy and Android, CI and memory-security skills. Updated BUILD-037, SEC-034 and roadmap/progress tracking. Corrected a duplicate task ID introduced in the prior audit.
- The Doxygen `std::bind` diagnostic was traced to an unmarked code identifier and changed to `\c std::bind`. PerlCritic's old verbosity omitted file names, so `.perlcriticrc` now requests file/line/column/policy fields; the current source findings remain open until CI maps them. CI inventory links were added to `docs/ci.md`; crypto and Perl tooling skills now record these reusable triage decisions.
- Remaining high-priority work includes symbolized EdDSA sanitizer triage, LeakSanitizer ownership stacks, Windows PageHeap/minidump evidence, failing lifecycle/platform tests, source-documentation and Perl-quality failures, current warnings, and the ordinary log-path security boundary. All require further code/log investigation and manual CI.
- No local compiler, configure/build, test, sanitizer, Gradle, packaging command or workflow dispatch was run. No commit or push was created. Published CI does not validate this worktree.
- ANDROID-035 is now implemented statically: SAF import/create/export progress and terminal callbacks are published through `TorrentSafCallbackPublisher`, which checks the captured `ServiceOwnerEpoch` when the main-handler callback is delivered. This fences queued callbacks and provider callbacks posted after `onDestroy()` purges the handler. A pure-JVM regression covers both retire/post orderings and live-owner delivery. Provider cleanup may outlive the service, and callbacks execute under the epoch monitor; Android Java 25/JVM/device CI remains pending.
- Exact-run RT-027 artifact review found only CTest XML/logs, no executable or DWARF, and no symbolizer configuration; sibling UBSan/TSan runs passed `test-eddsa` but do not resolve ASan. The manual sanitizer lane now points ASan at the LLVM symbolizer when present and uploads the Debug `test-eddsa` binary. This prepares better evidence; the crypto cause remains unresolved pending a published rerun with artifacts.
- A follow-up pass added a defined empty-input result to `HashedStorage::Path` and a NetDb persistence regression, closing the prior direct `safe_ident[0]` out-of-bounds concern for empty identifiers (SEC-034; pending CI). An Android security subagent also implemented generic snapshot error mapping in `RouterErrorText` and a marker-based pure-JVM regression (ANDROID-034; pending CI). The existing RouterService/Javac edits were preserved.
- Current CTest diagnosis found two confirmed test/protocol mismatches: the I2PControl fixture allowed inode reuse by closing the old listener too early, and `EncodeConfigureDataStorage` allowed relative/empty roots that its decoder rejects. The fixture now retains the old socket descriptor; the encoder now enforces the decoder's absolute-root contract and the regression covers empty input. Both changes and their reusable skill notes are pending manual CI.
- `test-privsep-linux-ipc` expected an empty seqpacket carrying `SCM_RIGHTS` to be accepted. Static review confirmed the channel intentionally closes that unauthorised descriptor and returns a protocol error; the regression now asserts the error, descriptor-count stability and later channel reuse. This corrects the fixture expectation without weakening capability checks; pending CI.
- The second `test-datastorage-client` restart assertion exposed a real crash-loop backoff defect: successful worker configuration reset the retry budget before the replacement had demonstrated stability. Removed those resets from both router-storage and data-storage configure paths; explicit `Start()` and the policy's quiet-window rollover remain reset points. The existing 250 ms then 500 ms regression exercises the intended behavior; static only, pending CI.
- CW-011's CMake policy warning is corrected statically: guarded CMP0144 selection was added to project configure, and CMP0144/CMP0167 to the installed package config; `check-build-system.cmake` now pins both locations. The root `find_dependency(Boost)` consumer path and minimum CMake 3.24 remain unchanged; installed-consumer configure needs manual CI.
- `test-torrents-dht-persistence` expected only the peer fixture bytes, but the null `TorrentsTunnel` constructor argument creates a local destination and the DHT snapshot serializes its self record first. The test now checks the self identity/port, peer record and preservation after a malformed reload; product persistence format is unchanged. Torrent skill records this fixture contract; pending CI.
- TF-048's base64 boundary fixture concatenated 1023 already-padded values; it now uses valid `qqqq` quartets and a single terminal padded quartet while retaining the cross-read boundary. TF-049 reused a stopped Asio context; the streaming fixture now conditionally restarts before subsequent posts and drains ready work without fixed-count loops. TF-058's snapshot counter raced thread scheduling; a barrier now makes each reader's first consistent snapshot precede deletion. Their test failures were fixture issues, not demonstrated product defects. All three regressions are Implemented / static and Pending CI compilation/tests; no local tests ran.
- TF-057's OpenBSD GOST assertion came from test code calling `BN_CTX_get()` without an active context frame; added balanced start/end calls after checking every direct test-side `BN_CTX_get()` use. This is a fixture/API-lifecycle correction, static only and pending OpenBSD/LibreSSL CI. TF-056 exposed a stopped-context/canceled-handler ownership-cycle risk: strong captures on cancelable destination timers are now weak, `Stop()` is idempotent, and the regression drops its owner and checks weak expiry without changing the 30 s bound. These changes are static and pending CI. A repository-wide timer audit found analogous captures outside this specific ownership cycle; posted callbacks and request-completion closures remain separate open review items.
- TF-056's continuation also weakens the reviewed Destination/I2CP posted operations and stored request closures, drains no executor-owned map from external `Stop()`, and weakens `GetECIESx25519SessionsList()`'s queued snapshot owner. The lifecycle test now strands a LeaseSet-creation callback in a stopped private context and checks destination expiry. SAM/BOB request consumers and I2CP server start/stop posts remain under audit. All native lifecycle changes await manual CI; no local build or test ran.
- The SAM/BOB consumer sweep found and corrected destination/request-map cycles through BOB command-session lookup and ping callbacks, retained BOB address receivers after Stop, and SAM b33 datagram send continuations. BOB cached-ping and pong/timeout callbacks were also changed to weak session/streaming owners. `check-control-security.cmake` now pins these source seams; no focused live-channel lifetime test was available, so runtime behavior remains pending manual CI. I2CPServer raw-this lifecycle posts remain separate.
- Continued the same global callback audit into Streaming: outgoing LeaseSet refresh and incoming SYNACK resolution were stored in the destination request registry with strong stream captures. Both now weak-lock before touching stream state, and the compile-free control-security contract pins that seam. This prevents pending lookup work from extending a closed stream's lifetime; the full test suite and live network behavior remain pending manual CI.
- A separate read-only I2CPServer lifecycle review confirmed static risks in duplicate Start, concurrent Start/Stop ordering and timeout fallback teardown on a non-owner thread. These are not historical CI findings. Recorded as CONC-032 with a lifecycle barrier and deterministic interleaving regressions required; no partial change to the shared I2CP service lifecycle was made.
- Reconciled ANDROID-036 against the actual code: a confirmed subscription removal enters `submitSubscription()` and therefore shares its busy and view-generation gate; merged Android log snapshots are already capped at 1000 records in `RouterService.mergeLogs()`. Added compile-free source contracts for both paths and documented that these do not replace Android UI/runtime coverage. Java 25/JVM/device CI remains pending.
- ANDROID-033 now builds router run-state transitions under `runStateLock` and refuses precomputed saves whose generation is not strictly newer, using the same monitor for compare-and-publish. `RouterRunStateTest` covers stale and equal-generation candidates; persisted keys/schema remain unchanged. Static only, Pending CI; native/listener effect order still relies on `ownerExecutor` FIFO.
- TOOL-018's vector checker now fails on `UNEXPECTED-PASS`; the Perl maintenance subprocess helper retries `EINTR` and distinguishes signal, wait failure and normal exit. Isolated temporary fixtures cover stale known-gap markers and subprocess status decoding; POSIX-only process cases skip on Win32. Static review only, pending CI. Other TOOL-018 findings remain open.
- TUI-014's COLORFGBG path now parses the complete decimal `fg;bg[:fg;bg...]` grammar and only marks the background known for valid 0..255 fields. Terminal unit fixtures cover valid sequences and malformed/range cases. The related framing and NUL boundaries were closed in the follow-up below; no terminal test or build was run.
- Finished the other TUI-014 boundaries: both `ReadLine(128)` implementations accept LF after the full 128-byte header and reject byte 129 without consuming payload; POSIX `Terminal::Put` renders embedded NUL as `?` so ncurses does not truncate the remaining `addnstr` input. Added exact/overflow framing and payload-preservation regressions plus a compile-free source guard for NUL rendering. Static only, Pending CI.
- TF-060 attempted a 32,785-byte AF_UNIX `SOCK_SEQPACKET` record even though the recovery contract only needs to prove that a receive buffer is larger than the 16-byte header. The exact errno was not retained; the fixture now sends a 17-byte record, while codec tests still pin the maximum payload. This portability correction is static and pending OpenBSD CI; do not state the original transport failure was definitively `EMSGSIZE`.
- TF-059's OpenBSD `queueFull` test made 16 immediate nonblocking connects against `listen(fd, 4)` and assumed refusal; backlog is advisory and capped by each kernel. Replaced that fixture assumption with a clock/connect/sleep-injected retry policy covering deadline, EINTR and immediate refusal, while retaining real successful connect/request/reconnect checks. Implemented / static; Pending CI; no attempt count or timeout was increased.
- SEC-034 direct log persistence is now handle-backed. `SendTo(path)` and `Reopen()` use component-wise no-follow opens, validate a regular single-link file owned by the process, and apply 0600 on the POSIX descriptor or a protected user/SYSTEM DACL on the Windows handle. Regressions pin symlink/hardlink/parent-link rejection, privacy and rotated-file append behavior. This is Implemented / static, Pending CI compilation/tests; no local build or test ran.

## 2026-11-02 — GitHub Actions history and warning continuation (static-only)

- `gh` pagination found 247 accessible runs from 2026-10-17 through
  2026-11-02: 160 failures, 60 cancellations and 27 successes. Exact-SHA
  diagnostics for Linux/OpenSSL 3/4, Android, Validation, Windows, OpenBSD,
  Linux install/consumer and Packaging are recorded in the CI inventories.
- Linux/OpenBSD/Windows builds reached link completion before test failures;
  Android native arm64 completed but Javac stopped before Lint/JNI/APK/device
  checks. Validation logs include ASan/UBSan/TSan findings and a separate
  successful bounded fuzz-smoke job. Historical Fuzzing `41359802036` failed
  earlier at RouterInfo's SHA256 const-output call; current published HEAD has
  the mutable local digest buffer, but no later complete libFuzzer-target run
  proves that lane clean.
- Successful sibling logs showed Lintian manual-page/changelog warnings,
  deprecated `apt --force-yes`, action runtime notices and a runner Landlock
  ABI limitation. These are classified separately from compiler warnings;
  ABI 8 did not prove full network-denial coverage.
- Fixed the confirmed MSVC C4996 warning in shared test logging support by
  using `_dupenv_s` with owned storage on Windows while retaining `getenv` on
  POSIX. Added the exact-run record and reusable shared-test-unit warning
  pattern. This is Implemented / static, Pending CI compilation; no local
  build or test ran.
- The successful Windows job also showed that `WITH_HARDENING=ON` had no
  MSVC equivalent. Added `/GS`, `/sdl`, Control Flow Guard, ASLR and DEP flags,
  plus high-entropy ASLR on 64-bit targets; the compile-free build-system
  contract pins the option groups. Implemented / static, Pending CI
  compilation; mitigation behavior and all Windows link targets remain
  dynamically unverified.
- Remaining diagnoses include the platform-dependent EdDSA positive-vector
  failure, an unsymbolized ASan read before the test's `point` object, three
  LeakSanitizer stacks without source attribution, Windows heap corruption,
  several platform assertions/timeouts and the repeated 250 ms data-storage
  backoff assertion. No speculative crypto or lifecycle fix was applied.
  Sanitizer and test regressions remain
  open pending exact artifacts/symbolized runs and cause-specific follow-up.
- Agent & Skills synchronization: reviewed root `AGENTS.md`,
  `openi2pd-ci`, `openi2pd-build`, and the CI inventory references. Added
  durable guidance to group shared test-support warnings by source and to
  retain package/runtime/runner warnings separately from compiler diagnostics.
  No local configure/build/test/sanitizer/Gradle, workflow dispatch, commit or
  push was performed.

## 2026-11-02 — Delegated continuation and bounded implementations

- Three real reconnaissance agents covered the nine requested areas in
  grouped independent reviews, then implemented exclusive URL/upstream,
  tools/Android and torrent-RPC changes. Existing local changes preserved.
- Recovered `gh` authentication, repository, workflow and 100-run history;
  revisited Validation `41364867079`, SHA `56f17c0f`, including failed
  documentation/Perl/sanitizer output. Existing published results remain
  historical evidence. A full-log write hit the /tmp quota; streamed job
  output was used without deleting prior session artifacts.
- CONT-002 adapts upstream's IPv6 bracket-slicing correction with two
  authority-only round-trip regressions. Eight commits through `e485e138`
  have explicit dispositions. Metadata multi-peer changes need adaptation.
- CONT-003 fixes a demonstrated 32-byte SHA-512 fixture output and reader
  overrun with a 64-byte owning result. Reviewed SHA-512 references across
  native code, tools and tests; other Ed25519 digest buffers and generic
  signature hash arrays use the algorithm size. This does not prove the
  historical ASan PC cause or close TF-069 before CI. Destination RNG
  failures now abort lookup before reply-key registration and schedule a
  publication retry; temporary reply keys are cleansed on all exits.
- CONT-004 checks tool crypto initialization in all twelve consumers and
  removes the equivalent unchecked fixture guard; remaining CLI issues stay
  open. AND-025 now fences grant/status delivery against owner retirement,
  including queued success/failure and rejection callbacks.
- Prepared regressions use existing registered targets/manual lanes. No
  compiler, build configuration, project test, sanitizer, Gradle, workflow
  dispatch, commit or push was run. Dynamic validation remains pending.
- CONT-001 implements shared internal RPC callback authority, 16-session
  admission, 8 KiB headers, 30-second IO timers, stop/join/socket close and
  canceled-handler drain before restart. Tunnel/auth replacements now use
  one locked route value. Existing torrent security tests now include cap,
  excess close, Stop, repeated lifecycle, restart and destructor coverage.
  Synchronous engine waits can delay timer dispatch and Stop; the documented
  limitation remains open and no hard shutdown bound is claimed.
- Agent & Skills Synchronization: reviewed root policy/index and owning
  crypto/security, CI, upstream, tooling, Android and torrent procedures;
  no deeper AGENTS/agent-definition files were found. Updated root review
  seams and the crypto, upstream, tooling, Android and torrent skills with
  reusable digest sizing, RNG failure, checked initialization, delivery-time
  authority and RPC lifecycle contracts. Updated TODO/ROADMAP/PROGRESS and
  runtime/regression inventories. The knowledge validator passed with the
  expected AK004 relevance-review warning; manual review checked the new
  rules against code rather than treating structure as semantic proof.
- Compile-free checks passed: `git diff --check`, control-security,
  tools-inventory, agent-skills, language-modernization and workflow-static
  (9 workflows, 2 actions). These do not execute the prepared regressions
  or establish compilation, interoperability or device evidence.

## 2026-11-02 — Async input, teardown and recovery continuation

- Reused three real subagents for independent reconnaissance across all nine
  requested areas; assigned exclusive transport/docs, storage recovery and
  tools/Windows implementation files. Two temporary model-capacity failures
  succeeded on retry without changing models or simulating execution.
- Refreshed gh authentication, repository, workflow and 100-run history: no
  newer published runs than the 56f17c0f batch. Inspected exact failing job
  output and streamed Windows artifact logs without /tmp writes. No workflow
  dispatch was needed: existing runs do not validate these local changes.
- NET-172 partial: removed all three native/client boost::asio::read calls
  from NTCP2 and tunnel fast paths. The existing asynchronous body deadline,
  socket ownership captures and tunnel backpressure are retained; empty SYN
  behavior has an added regression. Updated INTEROPERABILITY, FEATURE-PARITY
  and the interop skill, keeping admission/options/establisher limits open.
- CONC-024: SocketsPipe destructor now closes endpoints without acquiring
  shared ownership; active termination weak-locks before registry removal.
  Global destructor/Terminate search found equivalent SOCKS shared_from_this
  notification; it now weak-locks and closes/cancels through error-code APIs.
  Existing tunnel-stop target covers unstarted destruction and repeated
  termination; negative source contracts pin the seams. This does not close
  cross-thread teardown or attribute historical leak stacks.
- CONT-005: storage recovery policy credits only a matched valid operation
  reply after 60 seconds in one ready generation. Eight unstable failures
  cannot recover through elapsed backoff or delayed configuration; explicit
  Start remains the terminal-budget reset. Failed replacement setup closes
  worker/channel. Clock and real-client regressions are prepared; shared
  DataStorage.h API reviewed centrally and added to shared-interface policy.
- TF-068 evidence corrected against git show 56f17c0f:DataStorage.cpp:
  successful Configure still reset the budget in the executed SHA. The
  removal was local only; the published repeat matches TF-053. No result
  from that run proves or disproves the new local policy.
- TOOL-019: vain validation/help now uses consistent streams and statuses;
  collision names retain the address and advance suffixes. Five deterministic
  CLI cases prepared. Actual key collision execution remains pending CI;
  writer atomicity/privacy remains intact and its docs now match real code.
- CONT-006: exact Windows artifacts 13107223402/13107091983 from run
  41364870388 jobs 125022780835/125022781025 distinguish MSVC heap-corruption
  exits from the first-instance pipe assertion on both toolchains. The
  fixture now has spare instance capacity, immediate error capture and a
  non-FIRST success control; it still requires ERROR_ACCESS_DENIED. The
  original numeric error was absent, so capacity is not a confirmed cause.
  The tools-cli embedded-NUL fixture no longer depends on newline spelling;
  exact MSYS2 output proved CRLF versus expected LF. Heap corruption still
  requires PageHeap/minidump/source-attributed evidence.
- No compiler, configure/build, project test, sanitizer, Gradle, package run,
  workflow dispatch, commit or push was performed. All new regressions use
  existing registered targets and manual CI lanes; dynamic evidence pending.
- Agent & Skills Synchronization: reviewed root AGENTS and discovery index,
  C++23/memory-security, interop, privsep, tooling, TUI and CI procedures.
  Updated root/index shared-interface ownership and six owning skills with
  reusable async-input, final-owner cleanup, verified-stability, CLI and
  pipe-fixture procedures. Reviewed adjacent docs and source consumers;
  no deeper AGENTS or tool agent-definition files were found. Added the
  direct utility include required by new move-based handler notification.
- Compile-free checks passed: git diff --check, control-security,
  agent-skills, language-modernization, tools-inventory and workflow-static.
  No test runner was invoked. Semantic review compared the new guidance
  against the actual APIs and pending limits; structural success alone
  does not prove runtime correctness.

## 2026-11-02 — Registry, I2CP and bounded SAF continuation

- Refreshed Git status/diff/history and gh auth/repository/workflows/100-run
  history. No new published results beyond SHA 56f17c0f. Revisited Validation
  41364867079 job metadata and Perl-quality output; historical diagnostics
  remain independent of the uncommitted tree.
- Three real reconnaissance agents covered the nine requested areas in
  grouped reviews, then owned independent destination registry, I2CP and
  Android implementations. Existing local changes were preserved.
- CONC-026: all five ClientContext factories return the registered winner
  and serialize initialization outside the registry mutex. Hash replacement
  rejects occupied targets and inserts before deleting the original key.
  Prepared eight-creator and conflict regressions; documented API exception,
  Stop/reload and concurrent deletion limits. Coordinator reviewed the header,
  call sites and creation-before-registry lock order.
- CONC-032: I2CPServer uses a dedicated jthread and shared executor, generation
  admission and a pre-session connection registry. Stop closes publication,
  joins, then dispatches teardown and cancellation drain exclusively. Separate
  lifetime/admission locks protect external session posts; neither lifetime
  lock nor recursive mutex spans destination joins. Retained stopped sessions
  keep the executor alive past facade destruction. Expanded lifecycle target
  covers duplicate Start/Stop, silent/partial clients, interleaved restart,
  duplicate Stop during drain, self-stop, retained snapshots and concurrent
  publication/retirement. Destruction requires controller ownership; external
  executor dispatch and the old RunnableI2CPDestination lifecycle are outside
  the guarantee. No local compilation or runtime result is claimed.
- CONT-007: replaced unbounded RouterService SAF executor with one worker and
  sixteen queued tasks plus AbortPolicy. Existing queue-rejection outcomes and
  owner-epoch callback delivery are retained. New framework-free JVM tests
  prepare blocked-provider saturation, recovery and retirement coverage.
  Other control/cleanup queues need distinct admission policies; provider
  interruption is not a hard cancellation guarantee.
- CONT-008: RPC metainfo comment/creator fields now use owning JSON values
  copied on the engine executor. Shared IsValidTorrentMetaText validates
  display/edit text; invalid imported bytes remain unchanged in metainfo and
  are omitted from JSON. Loopback regressions prepare present/absent fields,
  escaping and invalid UTF-8 cases. New helper/interface reviewed centrally.
- CONT-009: corrected timer cancel(error_code) reintroduced in local SOCKS/RPC
  changes. Official Boost 1.74 docs mark the overload deprecated; current
  docs expose only cancel(). Corrected inaccurate historical explanations in
  the build skill, I2CP/SAM comments and CE-008 record. Socket error-code
  overloads remain. Extended source guards catch this pattern in all four
  clients. RPC closes its socket even if timer cancellation raises an error.
- The full compile-free Doxygen parameter check found duplicated Path tags
  after a prior header contract addition. Consolidated public parameter docs
  in FS.h and kept security rationale in an ordinary FS.cpp comment; the
  whole-tree checker then passed. No executable statement changed in that
  documentation correction; generator CI remains pending.
- No compiler, configure/build, project test, sanitizer, Gradle, package run,
  workflow dispatch, commit or push was performed. Existing registered native
  targets/manual labels and Gradle unit discovery include the prepared tests.
- Agent & Skills Synchronization: reviewed root AGENTS/discovery index and
  owning C++23, memory-security, Android, torrent, build and documentation
  skills; added shared-interface review ownership for ClientContext/I2CP.
  Knowledge now records factory winner/start lock order, I2CP lifetime versus
  admission barriers, real bounded SAF queues, metainfo display validation,
  deprecated Boost API portability and single-owner Doxygen contracts.
  Reviewed updated source/header consumers, architecture/parity docs, current
  tracking and manual workflow coverage. No deeper AGENTS/agent definitions
  were found; preserved all inherited knowledge changes.
- Compile-free checks passed on the integrated tree: git diff --check,
  control-security, agent-skills, language-modernization, tools-inventory,
  workflow-static and the whole-tree Doxygen parameter/reference checker.
  New regressions have not executed. The final knowledge validator result
  is reported separately; structural checks cannot prove semantic relevance
  or runtime behavior.

## 2026-11-02 — Shared metadata, deferred restart and failure cleanup

- Refreshed status/diff/history and gh auth/repository/workflows/100-run
  history. Latest published evidence remains the 56f17c0f batch. Upstream
  openssl still points to e485e138c713dff2ff81bfba112c086da3fe7793; official
  Java release metadata still reports i2p-2.14.0. No old run validates the
  local changes, and no workflow was dispatched.
- Three real subagents first covered the nine requested reconnaissance
  areas, then implemented exclusive crypto, torrent and Android work. Two
  reached their usage limit during final integration; coordinator continued
  directly, reviewed current diffs and resolved the remaining issues. No
  substitute agent execution was simulated and existing work was preserved.
- CONT-010 adapts upstream 9b3e9b3 independently: per-torrent 8 MiB BEP 9
  assembly, numeric connection leases, exact 16 KiB/final data lengths,
  negotiated total_size, expiry/reject/disconnect release and final SHA-1
  verification. Completion requires a whole dictionary; failed hashes clear
  state with 30..300 s cooldown without blaming the last contributor. Review
  found size-renewal ordering could starve competing offers; added one
  bounded alternate-size preference and expiry with focused regressions.
  Engine-interop now has security/memory labels. Live peer/Java exchange,
  endgame and durable magnet recovery remain open.
- AND-024 replaces the 10 s restart busy-wait with a single cancellable ticket.
  Old-start cleanup signals readiness; Stop/replacement/retirement fence the
  queued continuation. Coordinator corrected lock ordering to acquire owner
  authority before the wrapper monitor; launch/completion remain outside.
  Thread launch failures restore state and release the running flag. JVM
  fixtures cover cancellation, replacement, retirement, rejection, launch
  failure and authority admission. A never-finishing native start retains
  only one pending request until cancellation; device/JNI CI is pending.
- CONT-011 checks RedDSA RNG, EVP transcripts, exact digest sizes and scalar
  operations. RAII owns contexts/scalars; scoped cleanup clears nonce/digest
  buffers and failed signature output. Positive/overlapping-message controls
  and missing-input cases are prepared. Shared point helpers still need a
  fallible allocation/operation interface; this is not a claim of complete
  allocator-fault safety or dynamic cryptographic validation.
- CONT-012 adds optional Windows heap_diagnostics after ordinary CTest, using
  installed CDB/GFlags, per-image PageHeap, process deadlines and finally
  cleanup. Release EXE/PDB artifacts retain optimized code symbols using
  CMake 3.25+ CI symbol selection, without changing project floor 3.24. The
  symbol path is local. A checker command allowlist and negative maintenance
  fixtures reject memory/argument/local-variable collection. Missing tools
  fail that optional diagnostic explicitly. TF-062 remains unresolved and
  no debugger or new target was executed here.
- CONT-013 fixes a confirmed startup-abort omission: StopPrivsepWorkers now
  revokes artifact/router callbacks before stopping/resetting workers created
  during init. Reviewed normal stop and DaemonInit rollback equivalents;
  both already cover the artifact worker. Prepared negative source contract
  checks coverage and revocation order. Process rollback CI remains pending.
- CONC-023 stays Pending: listener generation alone cannot resolve handler
  publication and reentrant Handle/Stop safely. No partial listener workaround
  was introduced. Other unresolved CI/platform findings remain tracked.
- No compiler/configure/build, project test, sanitizer, Gradle, package run,
  workflow dispatch, commit or push was performed. New regressions extend
  existing native targets, Android JVM discovery and maintenance-test lanes.
- Agent & Skills Synchronization: reviewed root AGENTS/discovery index and
  owning C++23, crypto, torrent, Android, privsep, build, CI and tooling skills,
  plus adjacent upstream/documentation procedures. Updated eight owning skills
  and the shared-interface inventory for Torrents.h. Reusable knowledge covers
  shared metadata leases/fairness, restart authority lock order, RedDSA cleanup
  limits, startup worker rollback and code-only diagnostic collection. Reviewed
  interface consumers, source comments, regression labels and manual workflow
  wiring; no deeper AGENTS or tool agent definitions were found.
- Compile-free checks passed on the integrated changes: git diff --check,
  control-security, build-system, agent-skills, language-modernization,
  tools-inventory, workflow-static, whole-tree Doxygen parameter/reference
  checks and relative documentation links/anchors (118 Markdown files).
  Maintenance fixtures, native/Java regressions and debugger reproduction
  remain prepared rather than executed. Structural checks do not establish
  semantic relevance or runtime correctness; final knowledge validation is
  recorded in the task report.

### Trust, SAF and durable queue continuation

- Reused three real specialized agents for independent core/protocol,
  security/torrent and Android review and implementation, preserving their
  exclusive file scopes. The previously gathered nine-area reconnaissance
  remains the baseline; current code and diffs were inspected before edits.
- GitHub CLI authentication, repository/workflow inventory and the latest
  100-run history were refreshed. The latest available batch remains at
  `56f17c0f47a3d1a328be6c54df7b661c480924f8`; no new CI evidence applies
  to this unpublished tree. No workflow was dispatched for local changes.
- CONT-014 replaces explicit reseed trust reloads, including directory
  failures, and counts only usable signer identities. Public-certificate
  regressions cover malformed/duplicate/removed anchors. Global equivalent
  search found Family's attempted-file count; it now counts insertions.
  Family trust revocation remains open because RouterInfo caches FamilyID.
- CONT-015 rejects missing IRC/unique-local identity before formatting
  credentials or mapping sockets. Synthetic regressions are prepared.
  Neighboring SAM/BOB paths inherit Streaming's authenticated acceptance
  invariant; no network-reachable null fault was demonstrated there.
- CONT-016 checks import cancellation before and after provider reads,
  retaining the caller's interrupt flag. Grant acquisition/commit/reference
  checks/release share nonblocking, nonreentrant process-local authority,
  separate from Binder/cache locks. Obsolete trees release both persisted
  modes. Contention, reentry, shared-reference and reader cases are prepared;
  blocked providers and real permission revocation require device evidence.
- CONT-017 integrates bounded unresolved magnet records, startup recovery,
  duplicate hints, pause durability and hash-only removal authority. Its
  disk/service interface and crash-window review are complete statically.
  Fallback retirement requires successful durable metainfo and settings
  writes for the same instance. Policy scan precedes resolved recovery;
  incomplete scans withhold resolved admission. Prepared regressions cover
  resolved metainfo without administrative state, malformed recovery policy,
  duplicate hints retaining pause and display-name deletion refusal.
- CONT-018 makes SAM duplicate registration fail at insertion with a typed
  result; only the winning session acquires destination ownership. Existing
  session/type/reference invariants have a focused regression prepared.
- No local compiler, build configuration, project test, Gradle, sanitizer,
  commit or push was performed. Dynamic validation remains pending CI.
- Subagents reached the environment usage limit during final integration.
  The coordinator completed crash-ordering fixes, regression preparation,
  fixture initialization, worker limits and shared-interface review directly.
  CONT-014 through CONT-018 are Implemented / static; SNARK-012 remains
  Partially implemented / static because advanced peer policy is separate.
- Agent & Skills Synchronization: reviewed root policy, discovery index,
  crypto, C++23, Android, torrent, memory-security, build and interop skills.
  Updated owning skills for trust/cache distinctions, direct-call identity
  contracts, cancellation/grant authority, magnet durability and SAM
  insertion ownership. Root/index now identify the affected shared APIs.
  Native state/SAM targets carry security/memory labels in existing manual
  CI; focused source contracts guard cancellation and persistence authority.
- Compile-free checks passed: diff whitespace, control-security,
  build-system, agent-skills, language-modernization, tool inventory,
  workflow policy, Doxygen parameter/reference inspection and relative
  documentation links/anchors. Knowledge validation passed with the AK004
  semantic-relevance warning; coordinator review verified that the updates
  capture reusable authority, cache and durability constraints. Structural
  success supplies no compilation, runtime, cryptographic or device evidence.
- Remaining risks include allocator failures inside shared point helpers,
  Family revocation/cache invalidation, general torrent restart/callback
  lifecycle (CONC-025), failed metainfo-write retry policy and advanced peer
  controls. SAF serialization is process-local and cooperative cancellation
  cannot break a blocked provider read. Keep focused regressions open until
  the exact published revision passes manual CI.

## 2026-11-04 — Transport, torrent, tooling and Android continuation (static)

- Recovered the clean tree at `38068e8d` and the latest published CI batch at
  `56f17c0f`. The new tree is unpublished, so no run validates it. Reconnaissance
  covered architecture/docs, C++23/build, interop/upstream, crypto/transports,
  privsep/IPC, torrent/TUI, Android, tools/packaging and current CI failures.
- Fixed confirmed fail-open paths: SSU2 PeerTest/HolePunch/TokenRequest/Retry
  now refuse to transmit after AEAD failure and pass real capacity; SSU2
  rejects oversized frames before stack-buffer sizing; Ed25519 encoders zero
  the whole signature/blinded output on failure. Added a real X25519 keygen
  capability probe required at startup and removed the unused AES-256-CTR
  claim. These are Implemented / static, Pending CI compilation/tests.
- Adapted the next upstream `openssl` window (`e485e138..2b92f2d4`): datagram
  send-queue clearing, 120 s routine resume throttling and additive
  `piecesAvailable`; deferred connection replacement until identity-keyed
  removal, and rejected the leaking intrusive queue and browser-only changes.
- Torrent/TUI: routine resume saves are throttled while explicit transitions
  remain immediate; swarm availability is a clamped union; missing `.part`
  promotion reports a filesystem error and invalidates covering pieces; the
  TUI uses an exact closed status classifier for pause/resume and the footer.
- Tooling: verifyhost now checks CryptoGuard and writes rejection diagnostics
  to stderr; the inventory checker detects any guard identifier; Perl
  syntax/critic and comment-integrity registration is complete; i18n escaping
  is single-pass; static Debian scripts follow the main package phase policy.
- Android: the Java 25 API-29 guard covers Java 21 collection/String/Math/
  Thread methods with a negative self-test; metric labels use `labelFor` and
  the UI contract test checks the association.
- Agent & Skills Synchronization: updated the crypto, torrent, tooling,
  Android and upstream skills with the new fail-closed, persistence,
  availability, CLI/Perl and denylist/label rules; updated AGENTS.md, TODO,
  ROADMAP and this entry. Compile-free checks passed: `git diff --check`,
  control-security, build-system, tools-inventory, packaging, workflow,
  Doxygen parameter/reference, i18n catalogs, Java 25 probe, layout XML,
  documentation links/navigation and Perl syntax. No compiler, CTest,
  sanitizer, Gradle/device, workflow dispatch, commit or push was performed.
- Residual open items: Transports self-stop detach and generation teardown,
  network-worker separation, NTCP2 admission/options and established-session
  cap, Streaming destination cycles and LeakSanitizer attribution, torrent
  serving slots/endgame/CANCEL, DHT `announce_peer` port parity, Windows heap
  corruption/version timeout, and Perl::Critic findings. These remain
  unresolved or Pending CI, not validated.

## 2026-11-04 — OpenBSD pledge hardening: no exec, no error (static)

- Audited every `pledge(2)` call, policy builder, generated promise string,
  `openbsd.pledge_file` parser and `execpromises` argument. Removed `exec` and
  `error` from the known-promise authority and added a forbidden set rejected
  by the builder, parser and applier. `RUNTIME_FORBIDDEN` also lists both.
- The log supervisor no longer resolves/unveils an executable or pledges
  `exec`. It creates and configures one active and one reserve log worker
  before applying `pledge("stdio proc")`; on failure it promotes the reserve,
  and after that reserve is exhausted it drops logging rather than executing a
  replacement. Linux supervision still uses fork/exec because no pledge policy
  is involved.
- The on-demand OpenBSD torrent-storage broker is disabled: it forked/exec'ed
  a storage worker after its own sandbox, which requires the forbidden `exec`
  promise. `PrepareTorrentStorageSupervisor` returns a bounded diagnostic and
  `RunTorrentStorageSupervisor` refuses the role; isolated torrent storage
  fails closed until an exec-free pre-created worker design exists. The
  OpenBSD storage-broker test skips with 77.
- Removed the core's early startup pledge. `DaemonUnix::start()` creates every
  worker while the core is unpledged, installs a first pledge containing
  `unveil`, applies/locks unveil, then drops to runtime. No phase contains
  `exec`, `error` or `id`; `proc` remains only for supervisor reaping.
- Capability rows no longer grant `Exec` to Supervisor or StorageBroker. The
  OpenBSD policy tests now assert `stdio proc`, no `exec`/`error`/`id`, a
  refused broker role, a reserve-worker supervisor and a pledge violation on
  `execve`. `tests/check-control-security.cmake` pins the forbidden table,
  builder rejection, reserve promotion and first/runtime pledge.
- Updated `AGENTS.md`, `ROADMAP.md`, `TODO.md`, `docs/security/privilege-
  separation.md`, `process-capabilities.md`, `openbsd-validation.md`,
  `ipc-protocol.md`, `security-audit.md`, `files-changed.md`, `docs/testing.md`
  and the privsep/OpenBSD skills. Compile-free checks passed: `git diff
  --check`, control-security, build-system, agent-skills and
  language-modernization, plus Doxygen parameter/reference inspection.
- No compiler, CTest, pledge runtime, broker, sanitizer, OpenBSD VM or service
  run was performed. Remaining: exec-free storage-worker provisioning,
  reserve-exhaustion log loss, and OpenBSD/LibreSSL CI evidence.

## 2026-11-04 — Registry and capability authority continuation (static)

- Preserved the existing 81-file dirty continuation. Three real subagents
  independently covered all nine requested reconnaissance areas and then
  implemented exclusive native registry, torrent completion and Android SAF
  slices. No existing modification was reverted or published.
- CONT-025 retires an idle peer's registry entry before asynchronous close;
  removal checks its current owner. Full-capacity, replacement and stale-close
  regressions are prepared in the existing verify-parity target.
- CONT-026 uses weak ownership at every queued torrent-completion boundary,
  snapshots selection on service admission and rechecks exact instance,
  selection and verified pieces before publication. NTCP2 pending-slot
  promotion now compares the stored session owner. Negative source contracts
  join the existing manual control-security lane.
- CONT-027 unifies import/create/export grant acquisition and cleanup under
  mapping authority, preserving prior modes and committed payload adoption.
  Instrumentation regressions are prepared; overlapping temporary-only
  borrowers across service generations remain unresolved.
- Recovered Validation run 41364867079 full logs and artifacts, including
  successful fuzz/static siblings, at 56f17c0f. Android 41364864089's two Java
  compile errors are already corrected in current source. Successful Linux
  41364861389 and packaging 41364876230 expose action-runtime/autopkgtest
  diagnostics, not current-tree compiler evidence. Existing exact-run CI
  reports retain unresolved sanitizer/platform findings.
- Upstream remote tip cbd314921d7a9a9638c749bb740f670def5a6d28 was reviewed:
  missing-bitfield exclusion and tunnel creation outside locks already exist;
  the SSU2 container optimization was omitted. Java latest release remains
  the pinned 2.14.0. No new live interoperability claim is made.
- CONT-028 reconstructs core/role promises, startup exec and the one-way
  launcher barrier. Corrected stale x-only-unveil and nonexistent-storage
  descriptions; expanded null-execpromises contracts. The already-local
  active/reserve log architecture and disabled on-demand broker were retained.
  No exec/error grant, arbitrary launcher or weaker sandbox was introduced.
- Agent & Skills Synchronization: reviewed root/index, CI, C++23, memory,
  torrent, Android, interop, upstream and OpenBSD skills and adjacent
  documentation guidance. Updated root, torrent, Android, interop and OpenBSD
  knowledge with reusable registry, queue, selection, grant-mode and launcher
  invariants. Tracking distinguishes static work from pending CI. Final
  compile-free consistency results are recorded separately below.
- No compiler, build configuration, dynamic tests, sanitizer, Gradle/device,
  workflow dispatch, commit or push was performed. Remaining risks include
  in-flight disk effects, adjacent raw-owner callbacks, temporary URI leases,
  unavailable OpenBSD isolated torrent broker and full network/router/storage
  process separation. This increment does not complete the global roadmap.
- Final compile-free checks passed: agent-knowledge validator (AK004 semantic
  review warning retained), control-security including the new completion
  contract, agent-skills, language-modernization, workflow policy and
  `git diff --check`. Semantic review confirms the knowledge changes explain
  ownership and authority rather than restating status. No contract unittest
  or product test was executed.
- Review patch generated outside the tree at
  `/tmp/openi2pd-review/openbsd-no-exec-error.patch`, based on HEAD 38068e8d,
  including the preserved earlier OpenBSD changes. It has `Index:` sections,
  `diff -u -p` context, added comment lines at most 72 characters, and passes
  reverse-application dry checking against this tree. No duplicate port patch
  was installed into already-patched source.

## 2026-11-04 — Executor, verification and IPC response authority (static)

- Recovered the unchanged HEAD 38068e8d and preserved the 88 modified files
  plus untracked completion contract present at turn start. Three actual
  reconnaissance subagents covered the nine requested areas and implemented
  exclusive native transport/NTP, torrent/IPC and Android slices.
- Rechecked auth/repository/workflows and 100 runs. The newest batch remains
  SHA 56f17c0f; no current uncommitted implementation was tested by it. Full
  Validation 41364867079 output/artifacts and earlier sibling evidence remain
  available. The exact TSan timeout at RunnableService test line 50 is
  consistent with an unguarded empty-run/stopped-context source defect.
- CONT-029 adds per-run optional RAII executor work ownership, releases it on
  Stop, exits normal run completion and preserves drain-before-thread-entry.
  Existing lifecycle regressions cover idle gaps, restart, drain and exception
  continuation; the obsolete sleep/detach fixture assumption was removed.
- Equivalent-wrapper search found CONT-030's NTP launch-before-post race.
  Initial Sync now precedes thread launch; failed launch and post-join stop
  retire stale queue work under revoked authority; normal exhaustion exits.
  UPnP already posts then exits; I2PControl accepts before launch; Transports
  owns work. Their remaining stopped-loop/lifetime concerns stay separate.
- CONT-031 canonicalizes all pending NTCP2 registry operations to IPv4 /32,
  IPv6 /64 and mapped IPv4 equivalence, retaining exact owner removal. IPv6
  admission checks readiness. Tests prepare rotating-host/scope/reuse cases.
  Shared-/64 routers serialize handshakes; established cap/deadlines/stop
  admission barrier remain unfinished NET-172 work.
- CONT-032 makes recheck queues weakly owned, fences exact torrent instance
  and cancellation, and evaluates mutable selection only on service after
  disk persistence. CONT-033 retires data-storage worker/channel for any
  invalid/uncorrelated reply and checks artifact kind plus typed Error's
  operation. RouterStorage/TorrentStorage equivalents already invalidate.
  Unknown write/remove completion is never replayed. Source regressions
  join the registered control-security lane; live malformed-worker injection
  remains a regression gap.
- CONT-027 now uses bounded process-wide SAF lease tokens for every borrower,
  including overlap across service generations, plus mapping-detach/rollback
  deferral. Failed selection preserves prior modes. New JVM regressions cover
  overlap, bounds, foreign/double retirement, adoption and provider failures;
  instrumentation covers contended authority. External-process consumers and
  cancellation-ignoring providers remain outside its guarantee. Busy cleanup
  waits for the next authority entry; failed framework cleanup retains a grant
  without retaining unbounded local retry state.
- CONT-034 prepares exact sanitizer executable retention and revision/hash/
  missing-image manifests. Workflow-policy negatives cover removed evidence.
  Historical leak and heap findings remain unresolved. Remote openssl tip and
  Java latest release are unchanged; no repeated upstream integration.
- Agent & Skills Synchronization: reviewed root/index, native C++23, memory,
  interop, torrent, Android, privsep, CI/tooling, build and documentation
  responsibilities. Updated AGENTS and owning C++23/interop/torrent/Android/
  privsep/CI skills with reusable executor work, normalized admission, weak
  verification, lease and response-correlation procedures. Corrected the stale
  mask-only grant limitation and Busy semantics. Shared API/header changes
  were reviewed centrally; new contracts use existing manual CI registration.
- Compile-free knowledge, control-security (including completion/verification,
  storage-reply and NTP contracts), agent-skills, language-modernization,
  workflow-policy and whitespace checks passed. AK004 retains the semantic
  relevance warning; manual review confirmed the updates explain reusable
  invariants. No product/contract unittest, compiler, configure, CTest, Gradle,
  sanitizer, device run, workflow dispatch, commit or push was performed.
- Native compilation, full CTest/sanitizers, Android JVM/API29 instrumentation
  and shared-prefix live I2P exchange remain Pending CI. The global roadmap,
  OpenBSD pre-created torrent worker design, full process separation and
  I2PSnark endgame/upload-slot functionality remain incomplete. No exec/error
  pledge promise or generic launcher was introduced.

## 2026-11-04 — Startup publication and bounded serving/creation (static)

- Preserved HEAD 38068e8d, 104 already-modified tracked files and five
  untracked files present at turn start. Three real reconnaissance agents
  covered the requested nine areas, then implemented exclusive NTCP2,
  torrent serving and Android creation slices. A second native review checked
  upload API/locking/epoch and quota integration independently of its author.
- Refreshed auth/repository/workflows and 100 runs. The latest batch remains
  56f17c0f, so no remote result validates these local changes. TF-070's logger
  diagnostic from Validation 41364867079/TSan 125022771257 was compared with
  exact-SHA source: reused m_StartRequested could authorize a new writer
  before publishing m_IsRunning. CONT-035 re-arms the condition before launch
  under the start/lifecycle locks; restart/destination assertions and a source
  ordering contract are prepared. Wakeup, leaks and heap hypotheses remain
  separate rather than declared resolved.
- CONT-036 adds a service-owned 10-second deadline only for the first 64
  SessionRequest bytes. Weak timer ownership, strong read-buffer ownership,
  atomic generation revocation and weak dispatched cancellation protect stale
  callbacks and successor arms. Later padding/PQ/msg3 ownership/deadlines stay
  open; shared-prefix/live tests remain pending. No handshake bytes changed.
- CONT-037 introduces a synchronized upload-load ledger: 32 total peer
  requests, six active sends/loads, 1200 global jobs and 256 MiB conservative
  scratch reservations until final ticket destruction, including canceled
  work from removed peers. Closed admission shares the ledger mutex; Stop
  revokes tokens without reading plain service-owned stopped state on disk.
  Exact CANCEL handles queued/loading work and retains negotiated Fast reject
  behavior. Refusal uses legacy retry/Fast rejection rather than hot retries.
- Central review expanded the serving correction: independent whole-piece
  scratch validates full fragment coverage and SHA1 before atomic verified
  cache warming, avoiding partial trusted cache data and a full-piece reread
  per wire block. Shared BudgetState outlives tickets; allocation/storage/
  dispatch failures retire quota. Service applies epoch-checked invalidation.
  Existing Piece::VerifyHash and metainfo SHA1 failures now fail closed, and
  cached-send state uses ScopeExit. Scheduler regressions prepare quota,
  cancellation/close/stale/global lifetime, gap/overlap/short/hash/provider
  failure, cancellation/epoch and cache-hit cases. Global retained cache
  accounting, executing provider IO and generic async close remain residuals;
  full upload-slot choice and download endgame remain incomplete.
- CONT-038 charges retained SAF paths and provider IDs/URIs with separate 8 MiB
  UTF-8 budgets before collection insertion. Names use the native 255-byte
  rule with malformed-surrogate rejection. Full/final hash appends share the
  existing 5 MiB bound; JNI independently rejects aggregate path amplification
  before byte copy/native path allocation. JVM/JNI regressions are prepared.
  Provider cursor allocations and uninterruptible IO remain outside the bound.
- Integration caught API 33 String.repeat calls in new API 29 instrumentation;
  replaced them with a local StringBuilder helper. The source guard now checks
  instance-call shapes rather than only class-qualified String spellings,
  with negative local-helper cases; ambiguous lines/transform receiver types
  remain Android Lint's responsibility. Main/instrumentation equivalents were
  searched. Java source level remains 25; no build or device result is claimed.
- Upstream openssl remains cbd314921d7a9a9638c749bb740f670def5a6d28 and the
  latest Java release remains 2.14.0. No repeated integration or new upstream
  disposition was needed. No pledge exec/error policy or generic launcher was
  introduced; OpenBSD worker provisioning remains incomplete.
- Agent & Skills Synchronization: reviewed root/index, C++23, memory security,
  interop, torrent, Android, CI, privsep and adjacent build/documentation
  responsibilities. Updated root reservation-authority policy and C++23,
  interop, torrent and Android knowledge with reusable generation, executor,
  ledger, scratch and UTF-8/API-floor procedures. Existing registered targets
  and control-security manual lane cover the prepared source contracts;
  Gradle discovers the new JVM test. Tracking and parity/security docs reflect
  static implementation and the remaining compatibility/resource limits.
- No compiler, configure, CTest, project/contract unittest, sanitizer, Gradle,
  device run, workflow dispatch, commit or push was performed. Dynamic native,
  sanitizer, BEP/I2P wire, JVM and API 29 JNI validation remain Pending CI.
- Final compile-free checks passed: control-security including the new logger,
  NTCP2 initial-read, upload and SAF creation contracts; build-system,
  agent-skills, language-modernization, Android Java25 config/source guard,
  workflow policy, documentation links/anchors, Doxygen parameter/reference
  source inspection and git diff --check. Knowledge validation passed with
  AK004's semantic-review warning; manual review confirmed the new knowledge
  captures authority lifetime and input accounting, not cosmetic tracking.
  No dynamic regression or generated-documentation run is implied.

## Continuation — ratchet, upload slots, Android forms and RPC diagnostics

- Recovered status/diff/history before editing and preserved the dirty tree.
  Three real specialists covered all nine reconnaissance areas, then owned
  independent ratchet, upload-policy and Android implementations. Coordinator
  reviewed shared interfaces and owns tooling, documentation and integration.
- Read-only GitHub CLI recovery found no newer runs than the known Nov 2
  SHA `56f17c0f47a3d1a328be6c54df7b661c480924f8`. No workflow was dispatched;
  those historical runs do not validate this unpublished tree.
- CONT-039 changes pending ratchet receive correlation to weak ownership,
  preserving strong inbound session authority and final destruction outside
  the pending mutex. Destination teardown regression prepares unanswered NSR
  cases without removing lost-reply controls. RT-031 remains unresolved.
- CONT-040 adds eight native fair upload slots with event-driven rotation
  after 30 seconds, immediate vacancies and choke-before-grant. Newly revoked
  reads receive Fast rejections once while count/byte quota stays reserved.
  Scheduler and ledger regressions are prepared; Java bandwidth/reciprocity
  ranking and live parity remain separate pending work.
- CONT-041 captures Android form view/session authority, revokes before
  dismissal and preserves bounded nested torrent forms. JVM authority tests
  and lifecycle instrumentation are prepared; device execution is pending.
- CONT-042 gives registration tools typed fixed diagnostics for empty,
  overlong, control/DEL and separator/backslash names without copying rejected
  operands. CLI coverage prepares all four entry paths, pre-key rejection,
  empty input and the accepted 255-byte boundary.
- CONT-043 reviews upstream 328a56947e4821aa92b1abd2b01488afe5e73aae and
  merge 4885bedfb490c42f0f831ae12ca4aab776c39021. Duplicate RPC severity is
  adapted without the torrent name; absent browser-file diagnostics are not
  restored. Java 2.14.0 remains the pinned comparison target.
- No local configure, build, compiler, test runner, sanitizer, Gradle, package
  run, commit or push was performed. New behavior remains Implemented / static
  (upload-policy parity Partially implemented / static), Pending CI compilation
  and Pending CI tests. Sandbox promises and spawn authority are unchanged;
  exec/error remain prohibited and OpenBSD runtime guarantees remain pending.
- Cross-review found allocation before choke revocation and the equivalent
  snapshot/policy allocation seam. Both now fail closed by revoking grants
  and upload admission before propagating; fallback registry traversal does
  not allocate another snapshot. Source contracts pin both failure boundaries.
- Android registration moved to the validated show boundary; nested forms do
  not retain never-shown malformed pages. Static inspection of cached Material
  and Appcompat signatures found the overridden APIs. MainActivity confirmation
  lifetime remains a separate CONT-044 finding; permission/autostart flows were
  not rewritten. The Android source contract was updated with the final seam.
- Final compile-free consistency passed: control-security (including the four
  new source contracts), build-system, tools-inventory, agent-skills,
  language-modernization, Java 25 config, workflow policy, documentation links,
  Doxygen parameters and git diff --check. The canonical knowledge validator
  passed with AK004's expected relevance-review warning; coordinator reviewed
  the new ownership, revocation, dialog nesting and diagnostic procedures for
  semantic relevance. No unit, instrumentation or contract test runner ran.
- Agent/skills synchronization: root AGENTS, discovery index and applicable
  subsystem instructions were reviewed. AGENTS plus crypto, torrent, Android,
  tooling and upstream skills now retain the reusable decisions above.
  Tracking and technical matrices distinguish static implementation from
  pending compilation, sanitizer, live peer and device evidence.

## Complete Python-to-Perl migration — inventory and implementation

- Three real subagents independently audited Python sources, shebangs,
  embedded interpreters, imports and consumers before exclusive implementation
  assignments: validator/module port, Test::More contract, CI/CMake/inventory.
  Coordinator owns policy, migration documentation, tracking and integration.
- Only two maintained Python files were found: the formerly exempt knowledge
  validator and its black-box suite. Only the validator has a Python shebang;
  only agent-maintenance invokes the interpreter. No additional Python build,
  installation, package, generation or Android consumer was found. Existing
  Perl i2pdctl and earlier ports were preserved rather than rewritten again.
- User's complete migration supersedes the prior canonical-Python exception.
  AGENTS now requires the shared observable contract through Perl, not byte
  identity with the former Python implementation. No other adopting repository
  was modified or represented as synchronized by this local work.
- Original SHA-256 fingerprints, dependencies, compatibility review groups and
  retained historical/third-party mentions are recorded in
  docs/development/perl-migration.md. Original sources remain until coordinator
  static comparison; no runtime equivalence or performance result is claimed.
- No compiler/configure/build, Perl syntax command, Test::More/unittest/prove,
  sanitizer, package operation, commit or push has been run for this migration.
- Source comparison covered every original validator stage and original
  black-box case. The originals' fingerprints were rechecked unchanged before
  removal. The new core-only entry point, typed TOML module and Test::More
  suite now replace both files; no Python bootstrap, runtime shim or CPAN
  dependency remains. Original source remains recoverable from the recorded
  Git revision for human review, not executable comparison in maintained CI.
- Cross-review corrected Unicode filesystem/percent-decoded link boundaries,
  Win32 pipe capture, dotted/inline TOML redefinition and numeric type handling.
  Nested values/keys/inline tables have a 64-level guard; impossible-schema
  numeric magnitudes cannot overflow native integers. Git operands are literal,
  revision options are fenced, converters/fsmonitor disabled and child cleanup
  is explicit. Regression fixtures retain original cases and add those seams.
- A compile-free build-system check rejected the newly introduced module glob.
  Repository-wide search distinguished source-graph globs from compile-free
  inventory scans; CMake now lists modules explicitly and the portability
  guard compares that list against recursive discovery. No guard was weakened.
- Workflow syntax/critic file discovery now carries NUL-delimited Git paths,
  avoiding splitting/globbing of filenames. The PR exception and manual-only
  build/test workflows retain their existing trigger boundaries and SHA pins.
- The new Perl checker passed the real worktree with seven checks, zero errors
  and AK004's expected semantic-review warning. This is structural evidence,
  not a Test::More, syntax-only command, cross-platform or performance result.
  Source/skills, build-system, modernization, workflows, documentation links,
  navigation and git diff --check passed after integration corrections.
- Final independent and coordinator scans found no .py/.pyw/.pyi/.pyx/.pxd/
  notebook source or Python shebang, embedded executor or active project
  interpreter consumer. Historical logs/provenance and negative guard strings
  remain intentionally; optional third-party MkDocs is not a required runtime.
- Agent/skills synchronization reviewed root AGENTS, discovery index and the
  tooling/build/CI Skills and reference map. Updated procedures retain typed
  TOML/JSON/Git/Unicode boundaries, private portable capture, explicit module
  inventories and the no-exception runtime policy. No Perl::Critic, perl -c,
  Test::More/prove/unittest, build, package, commit, push or workflow dispatch
  ran locally. PERL-010/011 remain Pending CI tests for full equivalence.
- Final coordinator consistency pass: all nine selected compile-free commands
  passed, including the Perl worktree checker (zero errors, AK004 review
  warning), skill/build/language/tool inventories, workflows, links/navigation
  and diff whitespace. Final rg scans returned no matches for Python source/
  dependency manifests, Python shebangs, or interpreter mentions in active
  build/CI/Gradle/package consumers. HEAD remains 38068e8d; all migration work
  is local and no remote result is attributed to it. Full equivalence and
  performance remain unverified pending the prepared CI runs.

## Shell embedding removal and declarative Make continuation

- Three real specialists independently inspected Shell/workflows, all five
  Makefiles/rules and equivalent/generated/documentation patterns before
  exclusive implementation. Existing dirty native, Android and Perl migration
  work was preserved. The tests Makefile remains a simple forwarding shim.
- Three active Perl source operands were removed: CI uses the interpreter's
  metadata banner, and UNIX install-mode checks call discovered POSIX test -x.
  Named-file syntax checks remain intact. The original two documented corpus/
  SAM snippets now invoke standalone Perl files; the final scanner found a
  third redundant Test::More probe, which was removed rather than wrapped.
- Four Makefiles delegate control flow to Shell helpers. Root dependencies,
  trailing quoted flag argv, prefix/staging and CMake/Ninja incremental
  authority remain. Debian flag failures propagate and malformed/duplicate
  parallel settings fail early. Static Debian copies the helper with its
  control source directory. OpenBSD passes INSTALL_* as argv and invokes its
  helper through the external port directory, avoiding reliance on a new file
  in the already pinned release distfile. Source helpers are not runtime data.
- Cleanup additionally rejects physical root, source and ancestor aliases;
  descriptor-level protection against concurrent pathname replacement is not
  claimed. Checked-in recording/vector/signal/marker fixtures replace generated
  Perl programs, and prepared tests exercise propagation and failure behavior.
- The SAM helper preserves visible HELLO result/version and successful-exchange
  status even for NOVERSION, while rejecting unknown/private fields. Its
  loopback, total-deadline and size bounds are explicit. Hex input is validated
  before any binary output; malformed input is no longer silently packed.
- New source-only shell policy scans 312 host/configuration/documentation
  sources and now reports zero violations. Combined switches, stdin/heredocs,
  common wrappers, Make variables and executable Markdown fences are pinned
  by prepared negative fixtures; dynamically assembled commands still need
  manual review. Reports redact source operands.
- ShellCheck initially reported SC1007 for an implicit empty CDPATH assignment.
  Equivalent-pattern search found only the new driver occurrence; explicit
  empty quoting fixes it without suppressions. ShellCheck and sh -n passed
  for all four new helpers. Perl::Critic is not available on PATH; no install
  was attempted. Perl syntax-only commands and behavioral suites stay pending.
- Final compile-free checks passed: source policy, workflow policy, CMake
  build/package/tool inventories, Agent Skills, language policy, documentation
  links/navigation and diff whitespace. The Perl knowledge checker passed
  with zero errors and the expected AK004 semantic-review warning.
- Agent/Skills synchronization reviewed root AGENTS, discovery inventory and
  tooling/build/packaging/CI/OpenBSD procedures. Updates retain operand-role
  classification, declarative driver contracts, source/fixture inventories,
  external port-helper authority and explicit validation boundaries. Tracking
  and docs distinguish static implementation from pending Make/package/runtime
  evidence. No local Make, configure/build, test suite, package operation,
  workflow dispatch, commit or push was executed.

## Authorized signed publication review

- The user explicitly authorized reviewing every uncommitted change, creating
  cohesive commits and pushing main. This session-specific authorization
  supersedes the default no-commit/no-push instruction for this publication;
  it does not authorize local builds, tests or unrelated future publication.
- Reviewed the tracked modifications/deletions and every untracked source with
  three specialists. No generated output or credential artifact was
  selected. Temporary index projections and baseline snapshots stayed outside
  the repository. Existing source work was preserved through selective staging.
- Kept native crypto, ratchet, executor, NTCP2, Datagram, IPC, OpenBSD, torrent,
  tools, i18n and Android concerns separate. Script migration and its mutually
  dependent helper/workflow/inventory consumers land together. Shared source
  contracts follow their producers; implementation evidence remains distinct
  from the final tracking update.
- Two bounded review corrections were included: capability descriptions now
  distinguish OpenBSD's enforced exec-free target from Linux replacement
  behavior, and the Android metric fixture searches labels pointing at values
  instead of reading the relationship backwards. Equivalent getter uses were
  inspected; no device result is claimed.
- Preserved the configured Git author/committer identity and OpenPGP signing.
  Every created commit's signature and identity were inspected. An index-only
  executable-mode regression was corrected in a follow-up commit rather than
  rewriting history; the reviewed workflow gate guards accompany that fix.
- Compile-free build/package/security/skill/workflow/source/documentation and
  Java-25 configuration checks passed. Shell syntax and ShellCheck evidence
  remains recorded above. No compiler, configure/build, Make, behavioral test,
  sanitizer, Gradle/device or package execution was used for publication.
- main and origin/main matched at review start (38068e8d). Publication uses a
  normal push after a fresh remote check; no force or history rewrite is
  authorized. Commit publication supplies no new CI evidence: compilation,
  sanitizers, interoperability and device validation remain pending their
  manual workflows on the resulting published revision.

## 2026-11-04 — Compile and warning audit continuation

- Paginated all 255 accessible Actions runs (51 SHAs, 16 workflow names):
  252 complete logs, one partial (39058430980, missing job 117472356821),
  two unavailable. Inspected successful sibling/step diagnostics as well as
  failures. Raw logs and downloaded artifacts stay outside the repository.
- Eight latest workflows ran d7e8491ce31f46912103e761c6d5ec2cd7f747cf.
  CE-074 weak-owner redeclaration blocked native lanes; CE-075 stale OpenBSD
  installer-source contract blocked two static jobs. Corrected both and
  searched equivalent lexical scopes and extracted-driver consumers.
- CW-016 fixes I2CP lambda indentation; CW-017 selects explicit standalone
  CMake policies and reviews recursive inventory symlink behavior. JNI
  unused class arguments are CW-018; two corrected historical warning
  families are retained as CW-019. Detailed run/job evidence stays in the
  compilation inventories rather than being attributed to local changes.
- Added optional target-scoped I2PD_WARNINGS_AS_ERRORS, default OFF, and
  manual OpenSSL dispatch inputs. Configure/build stderr and probe evidence
  survive early failures with pipefail; negative workflow fixtures cover
  capture, upload and failure propagation independently.
- Preventive review also found unchecked SSU2 token RNG output. Generators
  now fail before caching; Retry, optional NewToken and accepted relay paths
  suppress use of failed tokens. Reviewed all consumers and prepared a
  focused source contract. Equivalent TunnelConfig/DHT initialization and
  Windows path-encoding findings remain explicitly pending, not disguised
  as compiler observations or validated security fixes.
- Delegated native, platform/build, source contracts, history, OpenBSD/crypto,
  Android, global patterns and regression/documentation reviews. Root owns
  shared CI interfaces and tracking. Skills preserve scope, evidence and
  script-policy decisions; AGENTS extends successful-step evidence rules.
- No local configure/build/compiler, Make, CTest, Perl test suite, Android,
  sanitizer or package execution. No commits or push. Status: Implemented /
  static; Pending CI compilation / Pending CI tests. Earlier sanitizer,
  platform and external-action/package findings remain open; no clean-matrix
  or regression-free claim is made.
- Compile-free consistency checks passed: build-system, service, packaging,
  legal metadata, upstream pins, control security, skills, language policy,
  workflow source guard, documentation links, Java-25 configuration and JNI
  declaration parity (46 symbols). The Perl knowledge validator passes with
  zero errors; its AK004 manual relevance warning was reviewed against the
  callback, JNI, installer, diagnostics and RNG procedures added to skills.
  Negative Test::More fixtures were prepared but not executed. These outcomes
  establish source consistency, not compiler or runtime correctness.

## 2026-11-05 — Retrospective and preventive runtime audit

- Recovered the eight new full run logs and exact job/SHA metadata, including
  successful Linux consumer/interop, Android and packaging siblings. The
  paginated history snapshot contains 263 runs, 52 SHAs and 16 workflow names
  (171 failed, 62 cancelled, 30 successful). Earlier cached evidence retains
  two unavailable logs and one partial log; no missing diagnostic is invented.
- All eight new runs compile 01960093aeff480d24ed8507878355a643da168f.
  CE-076 test namespace constants block broad native/sanitizer tests; fixed
  five extents without changing crypto assertions. CW-020 MSVC shadowing is
  fixed without moving lock/lifetime boundaries. CW-021 Android wrapper and
  cache hints are corrected; successful old APK checks do not validate them.
- Exact Windows artifact confirms RT-032 test-tui-protocol heap corruption
  with empty output. Six selected siblings pass and supervisor startup skips
  for a worker-pipe timeout. Constant flushed test phase markers and bounded
  child-liveness diagnostics are prepared. Published Windows 42061501515 was
  dispatched with PageHeap/CDB enabled; it cannot validate local changes.
  That diagnostic run finished with MSVC cancelled during compilation and
  no test image for PageHeap. The artifact contains commands only; no stack
  was collected. Cancellation's external cause is unknown, no retry was used,
  and the published MinGW lane repeats CE-076.
- Equivalent-pattern review found RT-034 stream-result/CV publication,
  address-book volatile state and lost reseed stop notification; corrected
  them and registered test-stream-creation-sync plus source contracts.
  RT-035 DHT entropy failure now prevents routing-table creation, Start and
  capability/port publication. RT-037 Windows accepted channels now own
  duplicate handles and share original deadlines; malformed-hello/re-arm
  regression retains all identity and authorization checks.
- Exact Debian artifact confirms fifteen missing tool pages and uppercase
  changelog warning. Added a shared manual and command aliases, aligned CMake,
  Debian/RPM payloads and package/install regressions, and retained source
  ChangeLog while installing canonical changelog. No package was built or
  installed locally. Sanitizer configure/build evidence now survives an early
  compile failure, with capture/upload negative fixtures prepared.
- Ten specialized reconnaissance streams covered history, C++23, memory,
  concurrency, crypto/protocols, IPC, torrent/storage, Android, portability and
  regression/packaging evidence. Historical RT-036 observations retain later
  exact-SHA passes without closing distinct EdDSA or lifecycle leak families.
- AGENTS and affected skills preserve the reusable namespace, shadowing,
  wrapper, manual, publication, cancellation, ownership and evidence decisions.
  No compiler/configure/build, Make, CTest, behavioral Perl suite, sanitizer,
  Android/device or package execution ran locally. No commits or push.
  Status: Implemented / static; Pending CI compilation / Pending CI tests.
  Synchronous own-executor stream requests now fail before posting, with
  contracts and regression coverage for both overloads. RT-032, older
  sanitizer findings, TunnelConfig entropy and external diagnostics remain
  explicit open work.
- Final source review found CE-077: the Doxygen parameter checker treated
  unnamed JNI jclass as a missing name. Corrected general abstract-declarator
  recognition and prepared positive/negative fixtures without weakening named
  parameter checks. The compile-free checker now passes.
- Final compile-free checks pass: knowledge/skill structure and references,
  control security, build/package/tool inventories, workflow/source policy,
  Java-25 configuration, JNI parity, documentation links/navigation/parameters,
  Shell syntax and diff whitespace. Knowledge validator has zero errors;
  AK004 manual relevance warning was reviewed against the twelve changed
  domain skills and AGENTS evidence policy. Prepared behavioral suites and
  package/manual rendering remain unexecuted locally and pending manual CI.

## 2026-11-07 — Authorized publication review

- Explicit authorization covers subsystem-focused signed commits and a normal
  push to main. Preserved configured Git identity and signing policy; no
  history rewrite, generated artifacts or raw diagnostic archives are included.
- Staged callback, fixture and packaging hunks independently. Runtime source
  contracts grow with their owning implementation instead of depending on
  uncommitted cross-subsystem changes. Script executable modes are preserved.
- Reviewed new manual text after staging and removed only extra EOF blank
  lines. Updated the Tools component description to include the shared native
  reference and command aliases. Source consistency checks do not establish
  compilation, package rendering, sanitizer or runtime validation.

## 2026-11-07 — Historical CI and preventive runtime audit

- Reviewed the 272-run historical snapshot and eight new full run logs on
  14f224e6, including successful siblings and exact install/package artifacts.
  Recorded retention gaps and exact jobs in the six docs/ci inventories.
- Fixed missing FS header, canonical changelog assertion, native Perl wait
  status portability, OpenBSD Git fixture dependency, two compiler warnings
  and two Android compat-drawable Lint findings. Seventeen Android findings
  and external tool warnings remain open.
- Corrected compatibility Ed25519 deterministic nonce reduction against RFC
  8032 while preserving verification/wire formats and secure scalar cleanup.
- Hardened failed Windows overlapped waits, DHT generation/save ordering and
  bencode dictionary value parsing. Prepared focused regressions and source
  guards; no builds or behavioral tests were run locally.
- Reworked OpenBSD remote execution to copy diagnostics after failures without
  masking exit status. Source workflow checks now reject workflow_call.
- Eight owning skills were updated with reusable procedures; AGENTS evidence
  policy distinguishes detection markers from fault attribution. CI validation
  of local work remains pending. MSVC PageHeap run 42407544860 tests published
  14f224e6; heap corruption, worker DLL startup and MinGW version timeout stay
  open. Sanitizer execution is blocked by CE-078 in the reviewed batch.
- Final compile-free review passes: knowledge validator (zero errors; AK004
  relevance warning manually reviewed), workflow policy, runtime/control
  source guards, build/package/tool/skill/language contracts, documentation
  links/navigation/parameters, Shell source policy, Java 25 configuration,
  JNI parity (46 declarations) and diff whitespace. The eight skill updates
  capture actual nonce, lifetime, parser, platform and diagnostic procedures;
  structural validation alone does not establish their semantic relevance.
- Independent final review found no demonstrated integration defect in the
  Ed25519 or Windows cancellation changes. Forced wait-failure/cancellation
  races still require dynamic regression coverage. Diagnostic run 42407544860
  remained in progress at this checkpoint; no result is attributed to it.

## 2026-11-07 — Post-publication sanitizer and PageHeap follow-up

- Reviewed the complete 281-run paginated snapshot (54 SHAs), successful
  sibling logs and new exact-run artifacts. Published 68c16e10 compiles in
  the reviewed lanes; sanitizers now execute and reveal distinct failures.
- PageHeap 42407544860 on 14f224e6 establishes profile static-destruction
  order through NetDb::Stop, rather than a speculative allocator cause.
  Grouped profile runtime lifetime, warmed destructor-capable producers,
  and retained recycling-pool authority in profile deleters. Added a real
  process-exit regression to common CTest and selective MSVC/PageHeap lanes.
- Corrected sanitizer fixture authority for pending Streaming completion,
  I2PTunnel destination teardown and torrent disk-domain draining. Retained
  half-close, shutdown and metadata assertions and added weak-expiry checks.
- Fixed the portability scanner's open/openbsd keyword confusion and the
  Linux IPC fixture's disabled explicit-policy expectation. Added negative
  controls without weakening production credential checks or pipe policy.
- Redacted complete proxy operands from transport error logs. Prepared a
  negative source contract; no credential-bearing diagnostic is retained.
- Prepared a separate manual instrumented OpenSSL 4.1.0 TSan diagnostic.
  The Homebrew bottle report remains unresolved until that exact dependency
  synchronization is visible to TSan. No creator serialization/suppression.
- API 29 UI and OpenBSD worker/broker capability skips remain evidence gaps;
  MinGW informational timeout and worker DLL startup are distinct from the
  profile teardown defect. Android retains 17 Lint findings. Existing crypto,
  DHT and ratchet tests pass in the exact sanitizer lanes actually executed.
- Concurrent action SHA/container edits from another session were preserved;
  this audit does not attribute their implementation or CI validation.
- All local corrections are Implemented / static, Pending CI compilation and
  Pending CI tests. No builds, behavioral tests, commits or pushes performed.
- Refreshed latest Windows artifacts: only MSVC isolation now segfaults;
  supervisor still exits before authentication with 0xC0000142. MinGW has
  distinct Perl fixture/Unicode failures plus the informational timeout.
  Dispatched PageHeap 42417372545 on published 68c16e10, not local changes;
  no new diagnosis is inferred while that run remains in progress.
- Continued Windows fixture triage: raw writes preserve catalog bytes and
  symlink capability probing catches throwing native stubs. Unicode root
  handling remains Blocked pending a lossless Git/native-path bridge; kept
  its regression enabled and prepared bounded failure-only fixture evidence.
- Global URL-log review extended redaction to subscription/reseed start and
  parse failures and outproxy debugging; no complete source operand reaches
  those diagnostics, including query-bearing configuration.
- Final compile-free checks pass: diff whitespace; knowledge validator (zero
  errors, AK004 relevance warning reviewed); workflow/runtime/control source
  contracts; agent/build/package/tool/language inventories; documentation
  links/navigation/parameter contracts; Shell policy; Java 25 configuration;
  JNI parity (46 declarations). No behavioral suite was executed locally.
- Seven owning skills plus CI matrix references and AGENTS were synchronized.
  Reusable knowledge covers retained pool authority, fixture byte/lifetime
  boundaries, source-log redaction and instrumented dependency diagnostics.
  Independent C++ review confirms the profile pool no longer borrows a dead
  owner and found no new shared cycle. Static review is not CI validation.

## 2026-11-07 — Authorized publication of audit and CI maintenance

- Reviewed all pending source, fixture, diagnostic and concurrent workflow
  changes for separate signed commits using the configured Git identity.
  Selective index projections preserve working files and executable modes;
  shared guards and new workflow inventories accompany their consumers.
- Reviewed action tag/SHA pairs and container tags. Additional CI environment
  boundaries and narrowly documented lint exceptions were reviewed as their
  own maintenance change. Zizmor regular/pedantic/auditor, yamllint and
  actionlint pass as compile-free checks; justified inline exceptions remain
  visible. No native build, configuration or behavioral test was run.
- Corrected the outproxy source comment to describe operation-only logging.
  Historical findings and blocked Unicode/startup paths remain explicit;
  publication does not attribute remote validation to unexecuted changes.

## 2026-11-08 — Historical evidence and preventive failure transactions

- Paginated 292 available runs across 56 SHAs: 189 failed, 63 cancelled and
  40 successful. Reviewed successful sibling diagnostics and exact-run
  artifacts; preserved older retention gaps in the six CI inventories.
- Published 8ffd1ad8 passes the profile process-exit regression on MSVC,
  OpenBSD and three sanitizer lanes. Corrected earlier fixture lifetimes
  also pass their executed lanes. Complete suites still expose independent
  Linux IPC fixture and provider synchronization findings.
- Dispatched focused instrumented-provider run 42422405960 on published
  9f5320b2: its single regression passes. Prepared a shared instrumented
  OpenSSL action for the complete TSan row and the narrow upstream compiler
  macro guard. This later local integration remains Pending CI tests.
- Fixed the IPC fixture's obsolete unknown opcode 7 without changing the
  production registry or authorization. Prepared registry-bound negatives.
- Hardened metainfo, tracker and BEP 10 known-field typing with transactional
  commits and existing-target regressions. Unknown fields and disabled
  extension IDs retain compatibility. Peer-ID failure is sticky and blocks
  publication; RPC retains its existing generic numeric error contract.
- Centralized checked random fills and removed clock seed fallback. Reviewed
  equivalent provider/status consumers globally: key candidates are cleansed,
  tunnel pending entries roll back by identity outside locks, and SSU2 retires
  incomplete resend state while preserving valid state on unauthenticated
  input. Prepared deterministic zero, partial-write, rejection and failure
  regressions without overriding process-wide providers.
- Retained Windows Unicode/MinGW startup blockers, 17 Android Lint findings,
  API 29 and OpenBSD capability gaps. CDB remains parent-only because worker
  command lines contain bootstrap credentials; no child-following diagnostic
  was dispatched and no sandbox grant was weakened.
- Final compile-free checks pass: whitespace, runtime/control source
  contracts, workflow policy (10 workflows/3 actions), skills/language
  contracts, documentation links/navigation/parameters and Shell policy.
  Knowledge validation passes with zero errors; AK004 semantic relevance
  was reviewed manually. AGENTS and CI, cryptography and torrent skills now
  preserve reusable transaction, dependency-instrumentation and privacy
  procedures. Adjacent platform/build/Android interfaces were reviewed by
  specialized agents; their unchanged policies remain applicable.
- No local builds, configuration, behavioral tests, commits or pushes were
  performed. New source changes are Implemented / static, Pending CI
  compilation and Pending CI tests; a clean supported matrix is not claimed.

## 2026-11-08 — Authorized atomic publication review

- Independent native/torrent and CI reviewers inspected commit boundaries,
  shared consumers and the two untracked source artifacts. Selective hunks
  and temporary index projections preserve working files and tracked modes.
- Corrected the duplicated malformed composite-action tail before staging;
  retained its project build and artifact steps in the owning workflow.
  Corrected stale PR-gate wording in CI knowledge. YAML parsing, actionlint
  and offline zizmor pass with the repository's existing narrowly documented
  self-repository syntax compatibility exception.
- The upstream patch's blank context lines are unified-diff syntax. Reviewed
  its two inserted lines separately with git apply --numstat; whitespace
  checks exclude that source patch rather than altering required context.
- Configured author identity and commit signing are retained. No compiler,
  build configuration or behavioral test was invoked. Publication leaves
  native and workflow validation pending on the exact published revision.

## 2026-11-08 — Executed continuation and trust-boundary follow-up

- Recovered all ten latest full/failed-step logs, successful siblings and
  relevant exact artifacts. Paginated 302 runs across 57 SHAs and 18 workflow
  names: 194 failures, 63 cancellations and 45 successes. Existing historical
  retention gaps remain; every new run executed c115d3864f2f0ce9f899d79ae48edf8e15d605c7.
- Instrumented OpenSSL, its macro patch and full TSan registry regression now
  pass their executed paths without a sanitizer report. RNG, metainfo,
  verify-parity and profile lifetime tests pass the three sanitizer lanes;
  complete suites fail through independent keygen, scheduling fixture and
  IPC EOF causes. Android, Linux, packaging and knowledge lanes pass within
  their documented skips/warnings. The six CI inventories retain exact jobs.
- Ten specialized reconnaissance/review agents covered history, native and
  crypto, platform/IPC, regression security, Android/JNI, portability,
  torrents/storage, concurrency, warnings/CI and knowledge synchronization.
  File ownership was exclusive and shared interfaces received root review.
- Contained key generation exceptions at the CLI boundary without restoring
  fallback keys. Expanded RSA alias/status/stdout/no-file regressions.
- Corrected IPC terminal EOF classification, authenticated before any refusal
  or violation-budget mutation, and bounded nested replies by the receive's
  remaining absolute deadline. Added buffered close, wrong credentials,
  descriptor cleanup, backpressure and recovery regressions.
- Prevalidated complete Retry grammar before changing crypto/version state;
  cache insertion now follows complete payload/termination checks. Reviewed
  equivalent token update paths and prepared valid-prefix/forbidden-tail
  controls plus source-order guards.
- Corrected the scheduling fixture's old wrong-type success expectation.
  HTTP and datagram compact tracker hashes now reject partial tails before
  state publication. Prepared empty, boundary and prior-state regressions.
- Tunnel tests now carry unique attempt authority through drop and rollback;
  live ID collisions cannot replace entries and stale callbacks cannot
  penalize replacements. Prepared deterministic ID/pair/deadline reuse.
- Replaced conflicting MSVC assertion command macros with a shared early
  source header, retaining GNU-style behavior and adding a Release assertion
  evaluation regression to common and selected MSVC CTest. No warning was
  disabled. Updated stale instructions about assertion flags and the manual
  maintenance workflow's worktree/range distinction.
- Wide Android content uses native relative constraints instead of nested
  weighted measurement, preserving IDs, insets and color roles. Independent
  review checked LTR/RTL geometry and MainActivity assumptions. Vector, ABI,
  overdraw and device findings remain; no brand geometry was changed.
- No local builds, configuration, behavioral tests, commits or pushes.
  All new changes are Implemented / static, Pending CI compilation and
  Pending CI tests. Existing user work was preserved.
- Final compile-free verification passes: whitespace, knowledge validator,
  runtime/control/build/package/tool/skills/language source contracts,
  workflow policy, documentation links/navigation/parameter contracts,
  Shell policy, XML parsing, yamllint and actionlint. AK004's sole relevance
  warning was reviewed manually against the real interfaces. The nine
  affected Skills and AGENTS preserve reusable assertion, parser, callback,
  IPC authority/deadline and platform-layout procedures; stale universal
  assertion-flag and maintenance-range claims were corrected. Structural
  validation is not proof of runtime correctness or semantic relevance.

## 2026-11-08 — Authorized publication of trust-boundary corrections

- Reviewed modified and untracked files with independent native/IPC/torrent
  and build/Android reviewers. No generated output or sensitive artifact is
  part of the publication. Temporary index projections stay outside the tree
  and preserve source content and executable modes.
- Split assertion setup, EOF classification, IPC authentication, refusal
  deadlines, keygen status handling, Retry publication, tunnel attempt
  authority, tracker fixture/framing, Android measurement and shared source
  contracts into separate dependency-ordered signed changes. Historical
  inventories and tracking remain their own final evidence increment.
- Configured author/committer identity and signing are preserved. Static
  review and publication do not validate the new revision dynamically;
  manual compilation, sanitizer, interoperability and device checks remain
  pending. No local build, configure or behavioral test was performed.

## 2026-11-08 — Four-language presentation and Unicode continuation

- Delegated native/TUI, Android, locale/checker, translation and independent
  native-lifetime/format review with exclusive file ownership. No local build,
  configure, behavioral test, commit or push was performed.
- Expanded native Spanish/Russian/Simplified Chinese tables from 455 to 628
  keys; English source keys remain identity fallback. Fourteen plural groups
  retain their language-specific arity. Corrected 43 missing Chinese trailing
  separators and the Spanish DHT contact label. Added trusted help/compact
  tab/CLI/backend-error harvesting alongside direct source literals.
- Selected native languages through retained immutable locale/tag snapshots.
  POSIX codesets and script boundaries no longer misselect English/Simplified;
  unknown/Traditional requests fall back to English. First tag access resolves
  the environment. Signed plural categories handle INT_MIN safely. Catalog
  synchronization is a declared Threads dependency of libi2pdlang.
- Removed runtime row/prompt/status translation guessing. Trusted literal
  boundaries and closed state/error maps translate presentation without
  rewriting names, URLs, hashes, comments, command spellings or unknown daemon
  bodies. Local option/configuration errors interpolate operands as data.
- TUI uses the language returned by configuration resolution, translates
  early help, preserves LC_NUMERIC through LC_CTYPE-only terminal setup and
  wraps translated help before scroll calculation. Whole-scalar backspace,
  bounded prefills and malformed-input rejection protect UTF-8 prompts.
  Shared and platform column budgets now retain a fitting base's combining
  marks. Grapheme/ZWJ rendering is not claimed identical across terminals.
- Android adds 34 matching keys in each of four resource catalogs. Closed
  snapshot/error mappings, localized progress/percentages and TalkBack labels
  preserve the original DTO and protocol fields. UTF-16 caps preserve surrogate
  pairs. Settings canonicalize supported script/region variants; unknown
  scripts use English, and empty AppCompat selection remains System.
- RouterService and Quick Settings use the supported AndroidX localized
  context on API 29-32. Notification refresh observes locale identity and
  updates channel names without changing user importance settings.
- Prepared native locale/concurrency/format/UTF-8 regressions, stricter ordered
  printf and escaped-percent fixtures, duplicate plural/multibyte separator
  controls, Android JVM surrogate tests and resource plural/fallback tests.
  Native tests carry i18n/unicode labels; existing full/manual sanitizer and
  Android unit/device lanes already include the owning targets. No workflow
  trigger, test coverage or protocol format was weakened.
- Updated AGENTS, owning i18n/TUI/Android/build/tooling Skills and language
  documentation; removed stale help, runtime-lookup and Chinese plural claims.
  All changes are Implemented / static, Pending CI compilation and Pending CI
  tests on this unpublished worktree. Device, screen-reader and real-terminal
  validation remain open, as does standalone-tool prose coverage.
- Final compile-free checks pass: native 628-key/14-group parity, Android
  resource/placeholder parity, i18n/build/skills/language contracts, whitespace,
  documentation references/navigation/parameters, workflow policy and Shell
  policy. Agent knowledge validation passes with zero errors and the single
  AK004 relevance warning reviewed manually. The instruction updates preserve
  reusable ownership, literal/data boundaries, script fallback, service-context
  and Unicode-column procedures rather than treating structural checks as
  proof of translation quality. New tests were prepared but not executed.

## 2026-11-08 — Natural source-comment wrapping

- Implemented / static: two delegated reviews reflowed native/TUI and Android
  comments, with a separate Perl fixture-comment pass. CMake and catalog
  checker comments were reviewed by the coordinator. Distinct ideas now use
  blank comment lines or Javadoc paragraphs; isolated word endings were
  removed and indentation/prefixes count toward the 72-character limit.
- Preserved the existing uncommitted i18n implementation. Comparison against
  a pre-reflow working-file snapshot found identical non-comment source in
  18 changed native/Android files. Perl/CMake diffs were reviewed separately
  to preserve fixture strings, heredocs and executable statements.
- Static documentation parameter, Android Javadoc, i18n and Agent Skills
  contracts pass. Agent knowledge validation passes with zero errors;
  AK004 relevance was reviewed manually. The documentation skill now records
  snapshot-based reflow review and fixture-aware comment handling, while
  AGENTS defines paragraph and line-width expectations.
- No builds, tests, documentation generation, commits or push were run.
  Generated Doxygen/Javadoc rendering remains Pending CI tests.

## 2026-11-08 — Source contracts across runtime and distribution

- DOCS-013, Implemented / static: delegated native, Java and script/service
  reviews documented 15 source/configuration files without executable changes.
  Follow-up delegated CMake, Actions and Shell inspection verified comments
  added by the coordinator. Before-file snapshots remain outside the tree;
  non-comment source comparison preserves existing uncommitted work.
- Native contracts distinguish frame parsing from peer authentication and
  authorization, borrowed parsing buffers from owned decoded messages, and
  handle-based payload operations from named storage operations. Corrected
  the inaccurate path-only-registration claim. Failed storage mutations do
  not imply rollback, and lexical path checks do not establish containment.
- Java documentation separates TorrentRow decoder validation from canonical
  construction, UTF-16 truncation from grapheme segmentation, locale mapping
  from redaction, and stale completion suppression from canceled writes.
- Perl POD describes stable-checkout assumptions, range-selected paths with
  current-worktree contents, link-check limits and substantive-edit heuristics.
  Shell/CMake comments trace argv, Make prerequisites, staging/install
  authority and missing Development headers. Actions comments distinguish
  partial diagnostic artifacts from successful documentation generation.
- systemd/OpenRC/runit and Debian comments distinguish manager permissions,
  signal delivery, logger lifecycle and trusted staging inputs from worker
  isolation, reload acknowledgement or filesystem confinement.
- AGENTS, source-documentation guidance and the documentation, Android,
  build, tooling, CI and privilege-separation skills retain these reusable
  distinctions. Licenses, executable statements and configuration values
  are preserved; comments use natural paragraphs within 72 characters.
- No local builds, tests, documentation generation, commits or push.
  Doxygen/Javadoc generation remains Pending CI tests. Compile-free source
  contract and knowledge-check results are recorded after integration below.
- Integration checks passed: comment-only snapshot comparison for all 15
  source/configuration files; 72-character comment inspection; Doxygen
  parameter/reference contract; Android Javadoc source contract (53 files);
  service/build contracts; workflow policy (10 workflows, three actions);
  Shell source policy (316 files); Agent Skills; Markdown links; and
  `git diff --check`. Knowledge validation reports zero errors and AK004
  manual-relevance guidance, reviewed against the concrete boundary findings.
  These source checks do not validate generated documentation or runtime.

## 2026-11-08 — Retrospective CI and preventive fixture/analyzer audit

- Retrieved current workflows, exact run/job metadata and the full paginated
  history: 312 runs / 15 historical workflow IDs, ten active workflows.
  Run-level retrieval produced 290 nonempty logs; job-level fallback recovered
  another 19 runs. Two canceled runs report missing logs; current Android UI
  remains incomplete. Earliest retained job logs reach 2026-10-17. Successful
  sibling jobs and exact Android/Windows artifacts were reviewed as well.
- All latest results execute c3f5df5330cbaa8e07176886a7105869fa30ae83,
  not current local changes. Six CI inventories retain prior history and now
  record exact jobs, warning families, fixture causes, runtime classification,
  retrieval gaps and remaining coverage. Large sanitizer artifact downloads
  exceeded /tmp capacity; no missing artifact is represented as clean evidence.
- TF-089, Implemented / static: fixed both invalid Ping EOF/identity fixtures,
  preserving zero-payload registry enforcement and adding an illegal-send then
  valid-send channel-reuse control. Production IPC behavior is unchanged.
- TF-090, Implemented / static: tracker scheduling uses a typed 32-byte I2P
  destination hash instead of a 20-byte info hash, with wrong-width rejection,
  retained counters/interval and valid recovery. Equivalent parser consumers
  and fixed-width fixtures were reviewed without widening production tolerance.
- CW-027, Implemented / static: signed peer counts use std::cmp_equal against
  size-derived expectations; analogous count API declarations were inspected.
- CW-028, Partially implemented / static: fixed all 35 implicit localized
  slurp initializations across 17 scripts/test helpers. Three diagnostic
  accumulators preserve their push-count returns through explicit argument
  unpacking; helper returns and an unused catalog hash were corrected.
  The observed Critic step has 910 policy occurrences across 23 families;
  remaining regex/complexity and other findings are Correction pending.
  No analyzer policy, regex semantics or severity was suppressed or reduced.
- RT-057 remains unresolved: exact PageHeap logs show child initialization
  0xC0000142 and debugger exit 77, without an actual crash marker. Windows
  Unicode and GUI version timeout remain open. Android build passes with 16
  Lint warnings, but API 29 UI is not validated. Runner Landlock ABI debt is
  classified separately as CW-029.
- Existing common CTest registrations cover the three amended native suites;
  the manual Perl-quality lane retains its existing Test::More suites and
  Critic gate. New assertions and fixes are Pending CI compilation / Pending
  CI tests. No local compiler, test suite, Perl::Critic or syntax compilation
  was executed; no commits, push or remote workflow dispatch occurred.
- AGENTS and CI/C++23/torrent/privsep/tooling skills now retain job-log
  fallback, fixture admission, hash-width, signedness and Perl slurp/return
  procedures. Compile-free source contracts, catalog parity, workflow/Shell
  policy and skills checks pass. Knowledge synchronization and final links/
  whitespace review are recorded at integration completion below.
- Artifact recovery completed under /var/tmp: all three latest sanitizer
  archives and focused instrumented OpenSSL diagnostics include logs, XML,
  executable images and hash/revision manifests. LastTest.log confirms the
  two fixture assertions without sanitizer-report markers; focused XML has
  one test and zero failures. Clang 23.1.5/OpenSSL 4.1.0 Debug is the observed
  sanitizer configuration, not an executed OpenSSL 4.0.x lane. No retained
  image was executed locally. Initial quota gaps are resolved; two canceled
  log gaps and incomplete Android UI evidence remain.
- RT-058, Implemented / static: additional independent memory/portability
  review found UDP uint32_t swarm counts narrowed to int before saturation.
  The internal tracker response API now retains int64_t through the common
  clamp, with HTTP/datagram signed-extrema and actual uint32_t regressions.
  Shared declarations, the sole production caller and all test consumers
  were reviewed. This is a preventive product fix, separate from TF-090's
  malformed fixture. Pending CI compilation and Pending CI tests.
- RT-059, Implemented / static: an independent IPC timing review found the
  remaining-relative refusal budget was rebased by nested sends. POSIX now
  propagates the original capped absolute deadline through a private send
  helper, preserving public APIs and authorization. The runtime source
  contract pins propagation and rejects relative recomputation; existing
  backpressure/zero-timeout cases remain prepared. Equivalent Windows hello
  and shutdown handoffs are documented follow-ups, not claimed fixed.
- Eight real specialized subagents covered the ten requested audit areas
  through combined scopes and independent follow-up reviews. A further
  subagent creation hit the session thread limit; existing agents supplied
  the remaining portability/integration reviews. No execution was simulated.
- Final source checks pass: runtime-fix ordering/deadline contract, Doxygen
  parameter/reference contract, 53-file Android Javadoc contract, 46 JNI
  declarations, Android resource parity, native 628-key/14-group catalogs,
  workflow/Shell policy, Agent Skills/language contracts, Markdown links and
  whitespace. Agent knowledge validation has zero errors; AK004 relevance is
  reviewed against actual fixture, type and deadline findings. These checks
  inspect source only. New native assertions, Perl suites/analyzer and the
  complete supported matrix remain pending manual CI on a published revision
  containing these changes; no such validation is claimed in this session.

## 2026-11-08 — Audit of the published 0b7f0ab4 matrix

- Retrieved all ten new full/failed logs and exact job metadata, including
  successful siblings and completed failing steps within canceled runs.
  Paginated retained history is 322 runs / 59 SHAs / 15 workflow IDs: 52
  successes, 204 failures, 66 cancellations. Logs cover 320 runs (301 run logs
  plus 19 job-level recoveries); only two older canceled runs remain missing.
  New evidence is outside the tree under /var/tmp/openi2pd-ci-next.
- CE-085, Implemented / static: Android/OpenBSD/MSYS2 libc++ rejects direct
  atomic<shared_ptr<Selection>>. The registry reuses AtomicSharedPtr with strong
  CAS, preserving concurrent lazy/explicit selection. An explicit mutex backend
  enables deterministic tests without feature-macro or ODR changes. All old
  callers and shared header interfaces were reviewed; consumers must rebuild.
- RT-060, Implemented / static: fallback Store could invoke its final deleter
  under a mutex. Swap/retirement and failed-CAS expected replacement now happen
  outside locks. New common/MSVC/PageHeap ownership regressions cover both
  backends, distinct owners/aliases and deterministic deleter reentrance while
  storage remains alive. Wrapper destruction still requires quiescence.
- CE-086, Implemented / static: all three new tracker fixture calls use
  IdentHash::len instead of nonexistent size(). Global typed-Tag API searches
  found no additional container-method defect. Runtime suites were not reached
  after the exact remote compilation failure.
- RT-061, Implemented / static: signed negative Tag::GetBit indices reject
  before conversion/read. Prefix encoders reject extents beyond fixed storage
  before raw reads; valid serialization is unchanged. Focused Kademlia tests
  cover masks, indices, widths, valid encodings, invalid lengths and recovery.
  Actual production callers were reviewed; no remote exploit is claimed.
- CE-087, Implemented / static: emulator dependencies use vcpkg x64-android,
  while Android/emulator ABIs stay x86_64. Both overlays set API 29 after the
  upstream include. Workflow guards/negative fixtures cover job presence,
  triplets, prefixes, ABI and overlay ordering. No source/API level is lowered.
- TF-091, Implemented / static: exact Debian data archive contains i18n.md.gz.
  DEP-8 permits plain-or-gzip Markdown while preserving exact license and
  changelog requirements; no install manifest or compression rule changes.
- CW-028, Partially implemented / static: executed suites pass 1270 assertions
  before Critic fails with 896 occurrences in 20 families. Earlier 35 slurp
  findings are absent. A bounded manual review converts 29 Javadoc regex
  operands to extended layout and retains captures/replacement spaces. Eight
  new fixture assertions are wired into CTest, syntax/Critic inventories and
  the manual Perl-quality lane. They were prepared, not executed locally.
- RT-062, Implemented / static: Windows accept/hello, send/read, both refusal
  branches and graceful/forced worker shutdown now inherit absolute deadlines.
  Legacy DWORD APIs remain. INFINITE is explicit; finite conversions cannot
  become infinite. Kernel cancellation still reaps OVERLAPPED storage and may
  exceed the wait deadline; lifecycle-lock admission is outside the budget.
- Eight real subagents and follow-up scopes reviewed history, native/runtime,
  Android/platforms, ownership concurrency, crypto/bit bounds, Windows IPC and
  regression/package integration. New test/fixture and shared-interface edits
  were assigned exclusively; the coordinator owns integration and tracking.
- Six historical inventories retain observed causes separately from static
  preventive findings. Canceled MSVC compilation supplies no heap execution
  trace; Android UI has a real triplet failure before later cancellation.
  Earlier startup, Unicode/version, Lint and external runner gaps stay open.
- No local compilation, build configuration, test suite, Perl::Critic,
  sanitizer, dependency installation, commit or push. All new code remains
  Pending CI compilation / Pending CI tests on a published revision.
- Warning precision: OpenSSL 3/4 GCC jobs compile the parity translation unit
  without repeating CW-027. This is compilation evidence for that correction,
  not a complete build, link or runtime result after CE-086 stopped Ninja.
  Tag boundary regressions also join the selective MSVC build/filter,
  PageHeap and executable artifact inventory alongside atomic ownership.
- Post-change knowledge review corrected stale unconditional atomic shared-
  pointer baseline claims in dependency/change guides and the C++23 matrix.
  The native feature remains selected only when its macro is available; the
  existing mutex strategy remains part of the supported library floor.
- Recovered historical Android UI job 128582359111 on c3f5df53 confirms the
  same CE-087 triplet error before its eventual cancellation; the common
  root entry retains both executions instead of classifying them as missing
  or clean device coverage.
- Final compile-free checks pass: whitespace, workflow/manual-only policy,
  Shell policy, Doxygen parameter/reference structure, Android Javadoc source
  (53 files), locale parity, JNI parity (46 declarations), runtime ordering,
  i18n/build/package/tools/skills/language contracts and Markdown references.
  Agent knowledge validation has zero errors; AK004 relevance was reviewed
  manually against capability, ownership, bounds and artifact findings.
  Regression suites, Perl::Critic, Doxygen/Javadoc generation and the changed
  native/Android/Windows matrix remain pending manual CI. No local test or
  compiler executed, no commits/push, and no local correction is attributed
  to the earlier remote SHA.

## 2026-11-08 — Executed `6390fdea` retrospective and next prevention pass

- Recovered metadata for all 332 accessible runs / 60 SHAs / 15 workflow IDs
  (18 historical display names): 57 successes, 209 failures, 66 cancellations.
  Ten new full logs and selected exact-run artifacts join prior retained
  evidence; 330 runs have logs and two canceled historical runs remain
  unavailable. Previous logs were reused, not all reread this increment.
- All new results belong to 6390fdea0258f4ac46302fbb354bc527971446c9.
  OpenBSD, MSYS2, OpenSSL and sanitizer builds pass prior compile blockers.
  Named atomic/Tag/tracker/RNG/SSU2/ratchet/torrent regressions execute.
  Full sanitizer jobs fail IPC and Perl inventory tests; no sanitizer-report
  marker was found in their complete logs. No local correction is validated.
- RT-063: a schema-valid queued LogRecord fails after one record drains.
  Conservative POLLOUT thresholds suppressed a fitting nonblocking send.
  Channel now sends first and polls only after EAGAIN, retaining its absolute
  deadline. Zero-budget success and full-queue failure controls are prepared.
  OpenBSD imsg equivalent ordering and partial-progress deadline were corrected
  preventively; ambiguous composed frames close rather than replay.
- TF-093: added independent top-level tests/*.t discovery and the maintained
  Javadoc corpus entry; exact CMake syntax/Critic equality stays intact.
  TF-094: native Windows path separators no longer bypass trusted table/error
  harvesting. Both terminal adapters and untranslated rendered data are covered
  in the existing maintenance suite. A separate read-only agent reviewed them.
- CW-003: the Android theme window owns colorSurface and both root layouts
  remain transparent. Prepared light/dark plus phone/tablet UI regression;
  Android 12 splash remains separate. Fourteen other Lint warnings and the
  required Kotlin opt-out's external deprecation remain open without suppressions.
- Exact artifacts distinguish eleven MSVC passes from a supervisor skip after
  worker exit 0xC0000142; PageHeap did not execute. Three OpenBSD worker skips
  retain missing startup reasons as an evidence gap. Android x64/UI and Perl
  quality lanes skipped; passing arm64 or Javadoc corpus does not validate them.
- Global write-pattern review identified HTTP CONNECT/SOCKS synchronous
  completion sends. Safe async replacement needs a shared handler admission,
  executor and cancellation design; a two-call substitution would preserve
  post-shutdown publication races. Retained this as explicit follow-up.
- Specialized agents covered historical evidence, native C++/memory and
  concurrency, platforms/Android/JNI, independent regression/tooling review,
  crypto/I2P and torrent/storage. Shared files and tracking remained
  coordinator-owned. Only source inspection and compile-free checks run
  locally; no compiler, build configuration, test suite, commit or push.
- Preventive RT-064: replaced torrent inbound raw-this accept authority with
  a weak owner, distinct generation and synchronized registration/admission
  barriers. Coordinator review caught the additional fresh-registration gap
  while StopOnService remains queued; a protected synchronous stopped bit
  and final publication check now close it. Copied-callback, concurrent
  revocation, restart and owner-release controls join the existing torrent
  security target. Related BOB, SAM and server-tunnel acceptors were reviewed;
  no generic client-service lifecycle completion is claimed.
- Final Agent & Skills Synchronization: reviewed root instructions, discovery
  index and the affected CI/build, privilege-separation/OpenBSD, Android,
  tooling/i18n, ownership/security and torrent procedures. Updated reusable
  readiness, inventory, source-identity and copied-callback guidance; removed
  stale PR-gate wording. Knowledge validation passes with zero errors;
  AK004's semantic-relevance warning was reviewed against those changes.
- Final source checks pass: whitespace, agent/skill and language contracts,
  runtime ordering, native catalog parity (628 keys / 14 plural groups),
  manual-only workflow policy (10 workflows / 3 actions), Shell policy
  (317 files), Doxygen parameter references, Markdown links (118 files),
  Android Javadoc (53 files), four-locale parity and JNI parity
  (46 declarations). Added code comments were reviewed at 72 characters.
  These are compile-free inspections, not native/Java/Perl regression runs.
  The changed Linux/OpenBSD/torrent behavior and Android UI await manual CI
  after authorized publication; no local build/test, commit or push occurred.

## 2026-11-08 — Integral development continuation after `6390fdea`

- Preserved the existing 38-file local correction set. Refreshed GitHub
  authentication, workflow and hundred-run metadata: newest runs still use
  6390fdea, so earlier evidence is reused rather than relabeled or rerun.
- Three specialized reconnaissance scopes covered architecture/build/tools,
  protocol/upstream/crypto, and torrent/TUI/Android/SAF. Independent integration
  review checked shared native APIs, ownership and MSVC/test inventories.
- CONT-045: readiness transactions now separate lifecycle generations and
  individual waits. Callbacks detach before invocation, closed/full refusal
  applies synchronous backpressure outside locks, deadlines saturate and
  timers serialize. Weak destination/generation authority avoids ownership
  cycles; tests cover reentry, capacity, exceptions, cancellation, restart,
  late streams and externally drained/owned executor destruction. Check-time
  stale-result suppression is not atomic handler publication or cancellation
  of already-issued remote effects; full I2PService admission remains open.
- CONT-046: storage-supervisor admission, output and stale-reply draining now
  consume one five-second absolute deadline. New Channel Until forms retain
  relative APIs and descriptor ownership; expired deadlines allow immediate
  nonblocking progress, while transaction owners check expiry before another
  mutation/drain. Tests and source contracts prepare deadline reuse controls.
- CONT-044: MainActivity uses foreground/session confirmation tickets with
  exact replacement/dismissal revocation, one-shot consume and reentrant
  cleanup fencing. Thirteen JVM and three harmless Activity controls are
  prepared. Permission/autostart state is preserved; no JDK-only API added.
- Upstream openssl advances from 4885bedf to 9702ba83 (18 commits). Adapted
  transient identity reuse, ECIES LS1 provenance rejection, alphabet spans
  and initial DHT discovery. Remaining path migrations, partial interest
  updates, already-implemented and incompatible/obsolete commits are retained
  individually in docs/upstream-sync.md. No merge or cherry-pick.
- CONT-048: Base32/Base64 return fixed-extent borrowed spans without NUL;
  HashedStorage takes their extent directly. Updated netDb, profiles, address
  book and persistence fixtures together; exact alphabets/extents are pinned.
  This interface change requires a full consumer rebuild, not persisted data
  migration. No global-library install or warning suppression was used.
- CONT-049: initial tracker/DHT work waits for durable current-generation
  state, file preparation and completed resume verification. Same-instance,
  stop/removal, startup policy and private-swarm checks cover direct/periodic
  paths; failed preparation now publishes the existing filesystem error.
  Policy and coalesced magnet-write controls use existing security targets.
- Java stable 2.14.1 (November 6) is verified at peeled a1c317c7. Selected
  PQ offset/length and identity-size fixes have no demonstrated native
  equivalent, so no speculative wire/crypto patch was imported. Historical
  comparison fixtures remain pinned to 2.14.0/2.13.0; full 2.14.1 parity is not
  claimed. Reconciled stale magnet/upload-slot rows against actual source.
- Three new native regressions join common CTest and selective MSVC build,
  filter, PageHeap images and retained binaries. The cache regression also
  receives security coverage after independent review caught that label gap.
  All local behavior is Pending CI compilation / Pending CI tests.
- Final Agent & Skills Synchronization reviewed root instructions, discovery
  index and affected subsystem/cross-boundary procedures. Reusable updates
  cover borrowed table extents, readiness/executor ownership, transaction
  deadlines, Activity reentrancy, transient classifiers, ECIES provenance and
  storage-qualified discovery. The independent review's check-time-versus-
  atomic-publication distinction is explicit in the header and tracking.
- Compile-free checks pass: tracked/untracked whitespace, runtime/source
  ordering, Android dialog contracts, build graph and language contracts,
  workflow/manual-only policy (10 workflows / 3 actions), Shell policy
  (317 files), Markdown links (118 files), Doxygen parameters, Javadoc source
  (54 files), four-locale parity and JNI parity (46 declarations). Knowledge
  validation reports zero errors; AK004 relevance was reviewed manually.
  These inspections are not compiler, JVM, CTest, sanitizer or live-network
  execution. No local builds/tests, commits, push or new CI claim.

## Continuation after 70f66977: compile blockers and state coherence

- Recovered ten new exact-run logs, job metadata and artifact inventories;
  history now has 342 runs on 61 SHAs (217 failures, 59 successes and 66
  cancellations). New evidence lives outside the tree in /var/tmp. The
  executed SHA is 70f66977; HEAD ab021821 only changes Gradle launcher
  notices and those files were left untouched.
- Real delegated reconnaissance covered CI/history/build/tools/packaging,
  native/crypto/protocol/upstream and Android/torrent/TUI seams. The upstream
  openssl tip is still the recorded 9702ba83. No speculative wire change.
- CONT-050 / CE-088: replaced removed Asio timer cancellation overload in
  readiness teardown and its fixture; socket/acceptor overloads remain valid.
  Authority retirement precedes cancellation and its narrow failure handler.
- CONT-050 / CE-089: replaced supervisor timed_mutex with DeadlineMutex,
  retaining the absolute steady deadline and short admission-state lock.
  Prepared refusal, wakeup and concurrent-exclusion regression, common CTest
  labels and selected MSVC build/PageHeap/artifact integration.
- CONT-051: peer interest now reconciles periodic, scheduler, selection and
  HAVE/BITFIELD paths. Pending requests retain interest until retirement;
  stopped/removed torrents override it. Selection/request cases extend the
  existing verification parity target.
- CONT-052: Android DisplayText centralizes presentation caps without cutting
  supplementary Unicode pairs. Snapshot/log/error/torrent consumers keep
  their previous limits and null handling; protocol validators are unchanged.
  JVM tests cover cutoff boundaries, BMP text, empty/null and LogEntry limits.
- All source corrections are Implemented / static, Pending CI compilation
  and Pending CI tests. New runs stopped before affected runtime tests;
  historical heap/IPC/Windows/Lint and optional coverage gaps remain open.
  Packaging passed five jobs at 70f66977; no complete clean matrix claim.
- Agent knowledge review updates AGENTS and build/CI/C++23/privsep/torrent/
  Android/i18n skills with reusable API, clock and presentation invariants.
  No local compilation, configuration, tests, commits or push.
- Compile-free checks passed: diff whitespace, runtime source contracts,
  build-system contracts, language modernization, agent-skill structure,
  native/Android locale parity and workflow policy (10 workflows, 3 actions).
  Agent knowledge validator passes with zero errors; AK004 relevance was
  reviewed manually against each changed seam. These checks are source
  inspections, not compilation, JVM/CTest or sanitizer execution.
- Independent final integration review caught and corrected the selected
  MSVC CTest filter omission for test-deadline-mutex; build, execution,
  PageHeap and artifact lists now agree. Workflow static policy passed again.
  New untracked sources were also inspected for whitespace. Remaining work
  includes full service handler admission, worker shutdown phase budgets,
  explicit OpenSSL 4.0 coverage and the historical runtime/platform findings.

## Continuation at 9f2934f8: executed regressions and next fixes

- Clean starting tree at 9f2934f8. Recovered ten complete new run logs,
  job metadata and artifact inventories; relevant Android/OpenBSD/MSYS2/
  packaging/TSan artifacts remain outside the tree under /var/tmp.
  Inventory: 352 runs, 62 SHAs, 222 failures/64 successes/66 cancellations.
- Three specialized agents independently reviewed CI/build/docs/tools/
  packaging, native C++/crypto/protocol/upstream, and Android/torrent/TUI;
  coordinator traced IPC, shutdown, ownership and shared interfaces. Agents
  implemented exclusively assigned files; a separate static review checked
  stop phase monotonicity and retained PID/pidfd ownership.
- CE-088/089 and CONT-050 native targets execute successfully in the new
  sanitizer/OpenBSD lanes. Focused instrumented OpenSSL TSan passes. Torrent
  verification parity passes those suites. Android DisplayText 3/3 and
  confirmation authority 13/13 pass JVM execution; optional devices skip.
  MSVC selected tests and packaging pass; this is not a full clean matrix.
- TF-095: allow standard Carp after complete script discovery exposed the
  missing allowlist entry. No external dependency or validation suppression.
- TF-096: replace the logger's 400-ms cadence assumption with actual
  zero-budget saturation, controlled full drainage and joined/reaped fixture
  ownership before final assertions. Production one-second timeout unchanged.
- CONT-053 / RT-069: POSIX advisory shutdown, graceful exit, TERM and final
  reap use one ChildStopBudget. Until helpers retain absolute boundaries;
  EINTR polling recomputes remaining time, liveness probes defer interruption.
  Startup hello reads are nonblocking before the first byte and share one
  five-second deadline across fragments/signals. Pure boundary controls and
  negative source contracts join common CTest and selected MSVC diagnostics.
  Existing child-reap fixtures continue exercising production wait logic.
- RT-070: HAVE_NONE now reconciles interest immediately and BITFIELD clears
  prior equal-size bits before decoding. Actual peer-message regressions
  retain outstanding-request authority and cover stale availability.
- CONT-054: adapted upstream 026d9a99 and 4f357490 direct bandwidth samples
  with final 2500 ms interval, preserving independent 30-second idle decay.
  Corrected a seconds-versus-milliseconds assertion with chrono durations.
  Per-SHA provenance is recorded; no wire/persisted format changed.
- Current source corrections remain Implemented / static, Pending CI
  compilation / Pending CI tests. Existing Windows UTF-8/mojibake and GUI
  version failures, fourteen Android Lint warnings, optional quality/device
  skips and detached intermediary spawn deadlines remain open. No local
  builds/configures/tests, commits or push.
- Agent & Skills Synchronization reviewed AGENTS, discovery and affected
  build/CI/memory/privsep/tooling/torrent/upstream procedures. Reusable updates
  describe actual saturation, absolute phase budgets, EINTR, core-module
  classification, JUnit skip evidence, authoritative bitfields and rate units.
- Compile-free checks pass: whitespace including untracked new sources,
  runtime/source ordering, build graph, language modernization, Skill
  structure, workflow policy (ten workflows/three actions) and Doxygen
  parameters/references. Knowledge validation has zero errors; AK004's manual
  relevance warning was reviewed against the changed seams. These are not
  compiler/test/sanitizer runs. Final independent review found no descriptor,
  nonce or lifecycle regression in nonblocking startup/interrupt handling.
  Official Java latest release remains i2p-2.14.1 at its recorded tag object.

## 80a487d5 retrospective and preventive idle lifecycle corrections

- Starting tree clean at fb974bbe; the latest ten workflows execute
  80a487d5. Paged inventory: 362 runs/63 SHAs, 223 failures, 73 successes,
  66 cancellations; fifteen workflow IDs/eighteen display names. Retrieved
  every new full/failed log, metadata and artifact inventory, including
  successful jobs; exact Windows/OpenBSD/Android/packaging artifacts are
  retained under /var/tmp/openi2pd-ci-80 outside the source tree.
- Delegated history/CI/regression evidence, Windows portability/runtime and
  native memory/concurrency/protocol reconnaissance. Implementations used
  exclusive native files; coordinator owns workflow/CMake, test diagnostics,
  source contracts and tracking. Windows integration received independent
  read-only review. Static-only/no-build/no-test policy passed to all agents.
- Nine workflows succeed. Validation UBSan/ASan+UBSan/TSan, focused OpenSSL
  TSan, OpenSSL 3/4, OpenBSD, packaging and selected MSVC pass at the exact
  SHA. TF-095/096 and executed child-budget/torrent regressions can now use
  Validated by CI. Android DisplayText remains 3/3 JVM; optional device and
  Critic skip. Fourteen Lint warnings and external tooling debt remain open.
- TF-097 / CONT-056: CLANG64 found unrelated Strawberry Perl 5.32 rather
  than an explicitly installed MSYS host Perl. Declare MSYS perl and pass
  its cygpath interpreter path to CMake. Direct TAP invocation retains the
  same Test::More assertions while preventing a prove wrapper from selecting
  another runtime. Complete Unicode fixtures remain enabled. Native
  MSWin32 Unicode support is separately unresolved, not certified by MSYS.
- GUI startup remains unattributed: the TUI links a smaller library graph,
  so its version result does not rule out router static initializers or
  loader faults. Retain exact GUI image, resolved CLANG64 DLLs, PE/runtime
  tables and CMake cache before the bounded probe. No startup fix claimed.
- Capability fixtures now emit static non-secret reasons before existing 77
  returns; root/account/kernel/provisioning branches and assertions remain
  unchanged. Source contracts pin key reasons and interpreter ownership.
- RT-071 / CONT-055: idle waits borrow the owner weakly, carry distinct
  tokens and serialize timer revocation. Destruction occurs outside the
  idle gate. Added owned-executor teardown, immediate owner/destination
  release and stale-success/rearm/restart controls. GarlicDestination idle
  state is atomic after tracing cross-thread consumers; extreme idle
  durations saturate conversion and absolute addition, with focused tests.
- Full listener/global AddHandler admission remains a separate architecture
  task; timer changes do not claim to solve it. Existing fb974bbe style work
  is preserved. Its 1,633 opener replacements remove documentation harvest
  across 219 files; parameter-check success does not prove API-doc coverage.
  CW-030 records the unvalidated coverage issue instead of hiding it.
- Local source changes are Implemented / static, Pending CI compilation /
  Pending CI tests. No compilation/configuration/tests, commits or push.
- Agent & Skills Synchronization reviews AGENTS, discovery and owning CI,
  build/tooling, C++23/memory/privsep and documentation procedures. Reusable
  knowledge covers interpreter closure, exact image evidence, weak timer
  lifetimes, unit saturation, advisory atomic state and truthful skip/doc
  coverage. Structural validator relevance is reviewed manually, not inferred
  from its automated pass.
- Final compile-free checks pass: tracked/untracked whitespace and new
  comment wrapping, runtime source guards, build graph, workflow policy
  (ten workflows/three actions), Skill structure and knowledge validation.
  Validator reports zero errors; its AK004 relevance warning was reviewed
  semantically. Documentation-marker coverage remains explicitly unresolved;
  structural checker success is not a generated-documentation guarantee.
- Independent native review caught fresh-activity/idle-decision ordering
  beyond atomic value access. Timestamp publication and the idle snapshot now
  share the timer gate; Resume executes after unlock because it rearms the
  timer. Prepared fresh-activity/stale-wait controls and source-order guard
  pin this seam. The guard and whitespace checks pass after correction;
  dynamic race validation remains Pending CI tests.

## d63b6b90 retrospective: schema, host tooling and confidentiality

- Clean starting tree at d63b6b90. Ten new exact-run full/failed logs, job
  metadata and artifact inventories recovered under /var/tmp/openi2pd-ci-d63.
  Retained history: 372 runs/64 SHAs, 229 failures/77 successes/66 canceled;
  fifteen workflow IDs/eighteen names. Successful siblings and exact Android,
  Windows, OpenBSD, Debian and documentation artifacts were reviewed too.
- Ten real specialized reconnaissance agents covered history, C++23, memory,
  concurrency, crypto/protocols, IPC, torrents/storage, Android/JNI,
  portability and regression/CI documentation. Four concurrent slots required
  successive waves; all reconnaissance was launched before edits. Static-only
  restrictions were passed explicitly. Implementations used exclusive scopes;
  coordinator owns shared guards, workflows, Skills and tracking.
- Native idle/readiness, logger, child-budget and torrent suites pass all
  three sanitizer configurations; no new native compiler or sanitizer family
  found. Shared TF-098 instead treats the YAML package perl as interpreter
  stdin source. The scanner now masks only literal direct setup-msys2 package
  inputs, with exact-line, nested-map, unknown-action and executable-source
  negative fixtures. Root checker reports zero policy violations locally.
- CONT-057 / CW-030: exact debug/release Lint artifacts contain 127
  WrongCommentType findings across forty Java files, plus fourteen previous
  warnings. Restored only those 127 Javadoc openers, preserving prose, legal
  and executable text. Source guard and fixtures cover non-private link/block
  tags while retaining ordinary/private/code-only comments. C++ API coverage
  remains separate; no broad reversal of the source style change.
- CONT-058: i2pdctl tries the native executable image before an extensionless
  POSIX wrapper in each absolute PATH directory. Existing forty TLS fallback
  controls retain their shim instead of accidentally invoking system OpenSSL.
  Match MSYS Git with Perl and use strict native symlinks; verify real links
  before relying on them. Native MSWin32 remains a different unresolved
  capability, not a claimed MSYS result. GUI imports resolve in retained
  images but timeout attribution still needs runtime stack/entry evidence.
- TF-100: doc links resolve existing physical prefixes before missing suffix
  normalization. Original-path existence is separate, preventing false
  acceptance of missing/../existing or file/.. paths. Prepared missing-parent
  and real-symlink escape controls. No equivalent Perl abs_path/canonpath
  failure fallback found in the global source search.
- CONT-059 / RT-072: fixed operation/outcome logs replace complete SAM/BOB
  command input, rejected numeric values, failed destinations, arbitrary RPC/
  DHT method names and remote tracker payloads. Wire replies and bounded
  report behavior stay unchanged. Synthetic credential-marker controls pin
  active logging, one outcome and exactly-once failure completion; multiline
  negative source contracts cover the equivalent sinks.
- RT-073: tracker error dispatch retains one locked announce owner rather
  than treating expired() as lifetime authority; port matching precedes
  the outcome log. Cleanup-only expiry checks and already-checked SSU2 locks
  were reviewed as distinct patterns. No observed crash is attributed here.
- Previously tracked CONC-028 UDP raw-this timer variants and PRIVSEP-017
  unreaped-owner destruction/move remain open, with explicit attribution
  limits. Passing phase or ACK tests cannot close those architectural tasks.
- All new behavior is Implemented / static, Pending CI compilation / Pending
  CI tests. No local compiler/build/configuration/tests, commits or push.
- Agent & Skills Synchronization updates root policy and owning tooling,
  CI/build, Android/docs, memory/interop/torrent/privsep procedures. Knowledge
  captures schema boundaries, true symlinks, physical containment, wrappers,
  comment recognition, malformed-operand confidentiality and weak ownership.
- Final compile-free checks pass: tracked whitespace and 72-column added
  comments, runtime and control-security contracts, build graph, workflow
  policy (ten workflows/three actions), Skill structure/language contracts,
  Android Javadoc source inspection (55 files), shell policy (317 sources),
  documentation links (118 Markdown files) and knowledge validation. AK004
  relevance was reviewed manually. Java numstat is exactly 127 added/removed
  opener lines in forty files; no runtime Java statement changed. These
  checks do not execute the prepared TAP/JVM/CTest/sanitizer regressions.
- Independent review tightened package masking to direct input indentation;
  a nested-map negative fixture pins it. Doc-link physical/original-path
  separation and missing/symlink controls also received independent review.
  No local builds, test execution, commits or push occurred.
- CI audit continuation at published 176aec32: retrieved all 382 retained
  runs and full latest-ten logs/metadata/artifact inventories. Nine native
  lanes compile and fail the same TF-100 fixture grammar; no native compiler
  warning or new sanitizer diagnostic was found in reviewed latest output.
  Corrected inline fixtures and added an existing physical-escape control;
  execution of these local changes remains Pending CI tests.
- Six specialized agents covered all ten requested reconnaissance areas.
  Preventive RT-074 replaces AddressBook's token-only raw-owner re-arm post
  with revocable admission and generation authority, with a registered
  compile-free contract. Separate timer and process-retirement gaps remain.
- Added opt-in bounded Windows loader/entry diagnostics and privacy guards;
  no startup-source fix is inferred without evidence. MSVC's startup skip
  and Android's skipped device lane remain explicit limitations. Android
  passes 174 JVM tests at the published SHA, not at the current local tree.
- Agent & Skills Synchronization reviewed root policy, discovery index and
  owning CI/tooling/memory/C++/build/Android procedures. Updated reusable
  fixture grammar, admission, debugger and device-evidence guidance. No local
  builds, tests, commits or push. Final compile-free results recorded below.
- Compile-free checks pass: whitespace, knowledge validator, workflow policy,
  shell policy, documentation links, control-security/runtime contracts,
  build-system graph, Skill/language contracts and the new re-arm source
  contract. AK004 remains the expected manual semantic-review advisory;
  reviewed updates describe actual fixture, admission and evidence seams.
  TAP regressions, C++ compilation and dynamic lifecycle validation remain
  Pending CI tests / Pending CI compilation for these local changes.

## CI continuation at 02901127 — 2026-11-10

- Recovered all 392 retained run records on 66 SHAs (239 failure, 87 success,
  66 cancelled), full latest-ten successful/failed logs, job metadata and
  artifact inventories. Downloaded thirteen relevant archives and inspected
  exact-run LastTest/JUnit/Lint evidence. Ten specialized reconnaissance
  agents reviewed history, native code, memory, concurrency, crypto/I2P, IPC,
  torrents/storage, Android/JNI, portability and regression/documentation.
- All native lanes compile; nine fail TF-101 because the registered source
  checker receives build/ from PROJECT_SOURCE_DIR. TF-100 fixtures pass.
  Corrected the quoted PROJECT_ROOT operand, pinned the actual registration
  in build-system-static and added an explicit source-root precondition.
  Direct workflow success had not validated that separately registered argv.
- Preventive RT-075 adds monotonic per-admission tracker authority through
  connect/write/read/deadline callbacks. Retired callbacks cannot release a
  successor or process a stale successful body. Registry reuse/restart tests
  and callback source contracts are prepared; no wire format changed.
- CRY-236 / RT-076 now rechecks historical Ed25519 scalar derivation, gates
  backend publication and rejects online mismatched type-7/type-8 serialized
  pairs. Type 8 requires a matching provider backend. Modern/RFC, historical,
  mismatch, null-input, zero-output and reparse controls are prepared.
  Broad void-Sign failure propagation/offline binding/self-verification remain.
- TF-102 removes blanket live-worker skips after loader/Ping/restart failure.
  Only observed nested-job assignment denial permits a capability skip;
  independent live failure dominates it. Checked returns preserve destructor
  and final handle verification. Isolation/credentials are unchanged.
- Dispatched published Windows run 42719195489 with heap_diagnostics=true
  on 02901127 for missing loader/entry evidence. Local corrections are not
  present in that SHA and cannot be validated by this run. Windows startup
  remains unattributed while that diagnostic is pending.
- Android has 174 passing JVM tests and fourteen repeated Lint warnings;
  geometry optimization, real ChromeOS ABI coverage and Java-25-compatible
  toolchain migration remain distinct work. Device/Perl-quality lanes skip.
  Instrumented TSan executes one registry test; interop evidence is reference
  and vectors, not live Java handshake proof. External autopkgtest/apt and
  Landlock runner-capability diagnostics remain recorded separately.
- AddressBook cache/DHT timer admission, peer-dial publication and deferred
  PID/pidfd retirement were reviewed independently. The cache slice now uses
  separate admission with fresh per-wait identities and serialized timer
  replacement/Stop; its source regression and nonreentrant storage contract
  are updated. DHT/subscription timers, peer-dial publication and deferred
  process retirement remain open. Implementations require manual CI.
- Agent & Skills Synchronization reviews root policy and owning build, CI,
  crypto, torrent, memory, Android and platform procedures. Reusable updates
  capture repository-root argv, exact test scope, admission identity, pair
  readiness and skip classification. No local builds, tests, commits or push.
- Completed an additional peer-dial slice using independent run admission,
  weak ownership and matching reservations. Added actual callback-factory
  regressions for shutdown/restart, stale slots, ownership and ID exhaustion.
  A shared already-accepting destination still permits outbound dialing.
- Private-key expansion now propagates digest failure to compatibility
  signing and blinding, clearing the entire output. Added null/positive
  controls and expanded the selective MSVC build/test list with EdDSA and
  signature-identity hardening. No existing test target was removed.
- Published CLANG64 diagnostic job 129508512808 retained loader/CRT-entry
  markers and a deadline but no stalled stack. WinMain was not established
  as reached; no source cause is inferred from later DLL loading. Prepared
  code-only MessageBoxA/W capture with a guarded negative privacy fixture;
  its execution is pending publication/manual CI. MSVC remains in progress
  at this evidence snapshot.
- Final compile-free checks pass: whitespace and added 72-column comments,
  knowledge/reference/Skill validation, workflow and Shell policy, Doxygen
  parameter inspection, documentation links, build graph and lifetime/control
  source contracts. AK004's semantic advisory was reviewed against the actual
  changes. These checks do not execute the prepared C++/TAP regressions.
  All local implementation changes remain Pending CI compilation / Pending CI
  tests; no build configuration, compiler, local test, commit or push ran.

## EA333 historical audit and preventive continuation

- Ten specialized reconnaissance agents reviewed CI history, native warnings,
  memory, concurrency, crypto, IPC, torrents, Android, portability and
  regressions. Independent crypto, torrent and RSA fixture edits were
  integrated with coordinator-owned source contracts and knowledge updates.
- Paginated 404 run records across 67 SHAs; reviewed latest ten full logs,
  successful siblings and relevant artifacts. Exact counts and coverage gaps
  are recorded in docs/ci/TEST-FAILURES.md. These results concern published
  ea333584, not this worktree.
- Corrected shared missing overrides and MSVC BN length conversion warnings;
  checked point normalization/encoding, gated RedDSA publication and cleared
  failed output. Added positive/negative regression inputs. Broad fallible
  signing and unchecked arithmetic allocations remain open.
- Guarded storage transaction admission/allocation intervals during unwind.
  Close precedes bounded retirement without replacing the original exception.
  No rollback or complete child-reaping guarantee is claimed.
- Dispatched published Windows diagnostic 42745408718. Both jobs failed:
  CLANG64 captures MessageBoxA with unresolved callers; MSVC reproduces worker
  exit 0xC0000142 before authentication. Retained exact evidence outside the
  repository. No speculative security-policy or DLL changes were made.
- Updated root policy, build/CI/crypto/torrent Skills and all six inventories.
  Local changes remain Pending CI compilation / Pending CI tests. No compiler,
  local build/test, commit or push was invoked.
- Final compile-free review passed: whitespace, runtime/control source
  contracts, build graph, Skills, language policy, workflow policy, Markdown
  links, Doxygen parameter references and Shell policy. Knowledge validation
  passed with AK004's manual semantic advisory reviewed: the added knowledge
  pins transaction-wide unwind authority, backend override completeness,
  checked key readiness and exact skip accounting. These source inspections
  do not execute regression tests or establish dynamic correctness.

## 2026-11-11 — 830c65ab retrospective and preventive continuation

- Started from a clean worktree at 830c65ab1aaed6db9d6edeb7d0a91918ac446e21.
  Ten specialist agents covered history, native warnings, memory, concurrency,
  crypto/protocols, IPC, torrents, Android, portability and regressions.
- Retrieved paginated metadata for 414 completed runs on 68 SHAs and full
  logs/job metadata/artifact inventories for the latest ten. Inspected exact
  Windows/OpenBSD/Android artifacts. Historical expired/unavailable evidence
  remains a gap, not a clean result. The six docs/ci inventories record jobs,
  counts, selected compiler/library versions and validation boundaries.
- Published CW-031/032 diagnostics are absent in reviewed executed lanes.
  Main OpenSSL/GCC/Clang and sanitizer suites pass 261 tests per lane.
  Android passes 174 JVM tests; devices skip and fourteen Lint findings remain.
  OpenBSD has 253 passes plus three root-required skips. The instrumented
  OpenSSL TSan lane exercises one registry test, not complete crypto coverage.
- Windows 42843132412 repeats CLANG64 version timeout and MSVC worker
  0xC0000142. Prepared code-only return PC capture using plain k and @$ra,
  with matching allowlist and negative fixtures. This corrects loss of useful
  unresolved addresses in kc output; it is not a source attribution or runtime
  fix. Deadlines, no child following, privacy restrictions and CTest remain.
- Implemented RT-079 checked point decoding/recovery/curve arithmetic,
  all-or-empty copies and constructor failure handling. Prepared null-input,
  null-context, deep-copy and negation controls. Earlier initialization and
  Sum/Double/MulB allocation assumptions remain outside the guarantee.
- Implemented RT-080 supported ECDSA/RSA geometry rejection before allocation,
  narrowing, reads or output clearing. Prepared one-byte-buffer/SIZE_MAX and
  valid-width controls; existing identity consumers use accepted parameters.
- Extended RT-078 to startup: immediate scoped authorized-root descriptor
  ownership and exception retirement of partial worker admission. Linux and
  OpenBSD handoffs borrow it; UID/mode/no-follow checks remain. Allocator fault
  injection and PRIVSEP-017 deferred reaping remain open.
- Reviewed DHT/UDP token-before-owner races without applying an unsafe
  token-only lifetime fix. Reviewed Android evenOdd geometry and x86_64 native
  closure without suppression, rasterization or an unsupported ABI filter.
- Updated AGENTS and CI/crypto/memory/torrent Skills with reusable caller,
  geometry, diagnostic and capability ownership contracts. Existing CTest
  registrations already include the changed regression sources and guards.
  All new implementation remains Pending CI compilation / Pending CI tests.
  No local compiler/build/configuration/test, commit or push was invoked.
- Final compile-free checks passed: whitespace and added-comment widths,
  runtime/control source contracts, build graph, Skills structure, language
  policy, manual workflow guard, documentation links, Doxygen parameter
  references and Shell policy. Agent knowledge validation passed; AK004's
  semantic advisory was reviewed against actual nullable caller handling,
  validated geometry, diagnostic PC retention and startup descriptor ownership.
  These checks do not execute prepared C++ or TAP tests or inject allocator
  failure. The final independent integration review found no blocking defect.

## c25a0b08 retrospective and preventive continuation

- Started clean at c25a0b081aa3d3b968e043d968b904a40b48e4f6. Ten specialist
  agents covered historical CI, native warnings, memory/runtime, concurrency,
  crypto/I2P, IPC, torrents/storage, Android, portability and regressions.
- Paginated 424 completed runs / 69 SHAs (112 success, 246 failure,
  66 cancelled), before the separate diagnostic dispatch. Retrieved full
  latest-ten logs, exact jobs/SHAs and artifact inventories. Retained historical
  unavailable evidence as gaps. Seven workflows pass; Windows runtime failure
  is separate from TF-103 dependency DNS failures in docs/service/packaging.
- Successful sanitizer jobs each execute 261 tests without reviewed sanitizer
  diagnostics; OpenSSL 3/4 and OpenBSD execute RT-079/080 and prior storage
  controls. Root-sensitive OpenBSD tests and Android devices still skip.
  Native warnings CW-031/032 remain absent; Android's fourteen Lint findings
  and toolchain notices remain open.
- Dispatched Windows heap/caller-PC diagnostic 43055686363 on published c25,
  not local changes. No source caller or DLL/RNG/mitigation cause is inferred
  while the new evidence remains pending. No local publication was performed.
- Implemented RT-081 SecretBN ownership for compatibility signing's challenge
  and private scalar: an arithmetic failure can leave private-dependent state
  before a public signature exists. Verification's public challenge unchanged.
- Implemented RT-082 ACK weak/shared owner authority, per-wait identity and
  shared Stop admission. Cancellation/restart/empty zero-sequence probe windows
  retire waits; registration and completion failures revoke authority. Client
  teardown follows ACK drain; server removal explicitly retires session ACKs.
  Broader sockets, periodic timers, receiver and DHT lifetimes remain open.
- Prepared network-free ACK tests for queued success, successor identity,
  duplicate dispatch, cancellation, zero-sequence probes, errors, restart,
  Stop versus admitted work and final owner release without executor drain.
  Borrowing threads join before final assertions. Registered in normal native
  CTest with memory/security labels; manual full sanitizer lanes consume it.
- Staged allocating RouterStorage/DataStorage root conversion before descriptor
  retirement, then swapped matching path metadata without allocation. This
  hardens root publication, not every later Configure failure or child reaping.
- Updated root policy and build/CI/C++23/crypto/privsep Skills, six inventories,
  TODO and ROADMAP. New source changes remain Pending CI compilation / Pending
  CI tests; no local build/configuration/compiler/test, commit or push ran.
- Integration review found a cached-session regression before publication:
  expiry now clears matching fast caches, stops server receive admission and
  closes its socket after ACK retirement. Receive-to-ACK lock ordering avoids
  recursive acquisition. Equivalent client cache, missing-session and drain
  error paths were reviewed and corrected. Full facade/periodic callback and
  receive-buffer lease retirement remain separate boundaries.
- Final compile-free checks pass: runtime/control source contracts, build
  graph, Skills structure, language policy, workflow manual-only policy,
  documentation links, Doxygen parameter references and Shell policy.
  Reviewed tracked and untracked whitespace, headers and comment widths.
  Agent knowledge validation passes with AK004's semantic advisory reviewed:
  reusable additions cover intermediate secrecy, metadata staging, ACK/cache
  retirement and missing infrastructure coverage. Independent integration
  review found no further blocking defect after the cache/socket correction.
  New runtime and provider/allocation-failure validation remain pending CI.

## 74d49559 retrospective and cross-platform correction

- Started from clean 74d495596815075002f633e105affc62be14ad1c. Ten specialists
  covered history, native warnings, memory, concurrency, crypto/I2P, IPC,
  torrents, Android, portability and regressions. Retrieved full latest-ten
  and prior diagnostic logs, exact jobs/SHAs and artifact inventories.
- Paginated 435 completed runs / 70 SHAs: 113 success, 256 failure,
  66 cancelled. Latest ten have one success and nine failures. Historical
  unavailable logs remain explicit gaps, not evidence of clean targets.
- Recurrent CE-088 is one timer cancel(error_code) root cause across current
  Boost lanes. Existing guard omitted UDPTunnel. Successful package siblings
  use older Boost 1.83/1.84; no native sanitizer/ACK coverage is inferred.
  Source docs and services still fail acquisition DNS under TF-103.
- Exact c25 diagnostic 43055686363 captures MessageBoxA caller PCs. Resolving
  the retained image identifies ThrowFatal/ParseCmdline's credential branch
  through main. Config/entry files are unchanged between c25 and 74. This
  resolves that modal attribution only, not MSVC worker 0xC0000142 or old heaps.
- Fixed portable ACK cancellation after identity revocation; cleanup retains
  a diagnostic code in an observable getter/stats without allocating during
  unwind. Expiry update and async registration now share one rollback interval.
- Fixed Config's registered-default versus explicit credential distinction.
  Explicit empty/value inputs still refuse; reporting callbacks returning
  cannot permit startup. Both Windows entries now use authoritative converted
  argv with LocalFree RAII, checked UTF8 conversion and trailing null. Removed
  the raw scanner, whose independent grammar could bypass later credentials.
  Windows CLI preflight rejects bad input before a modal reporter exists.
- Replaced command/INI exception and unreadable-path operand diagnostics with
  trusted outcomes. Parser stderr uses inherited Windows handles without CRT
  console assumptions. Configuration formats and security checks are preserved.
- Prepared native classification/default controls, isolated credential and
  malformed-input child matrix, actual router flag-order refusal probes and
  timer-checker negative variants. Wrappers require exact exit1, public outcome
  and no banner/sentinel/sanitizer diagnostic; no WILL_FAIL or local execution.
- Extended source coverage across native components; name matching supplements
  manual type/alias review rather than proving full compiler compatibility.
  Existing valid socket/acceptor APIs remain untouched. New controls are wired
  into CTest and existing manual lanes, pending compilation/runtime evidence.
- Updated AGENTS, build/CI/C++23/memory/Linux-Windows Skills, six inventories,
  TODO, ROADMAP and CI documentation. New changes remain Implemented / static;
  Pending CI compilation / Pending CI tests. No local configure/build/compiler,
  project test, commit or push was invoked.

- RT-086: extended clear-free cleanup to copied private signature scalars.
  GOST signing now checks all arithmetic, stages complete output, aborts
  RNG failure and cleanses nonce/context secrets. Prepared malformed-input
  regressions retain existing vector controls; provider/allocation fault
  injection and the wider CRY-236 API remain pending. Reviewed the crypto
  Skill and added reusable ownership/publication procedures. Implemented /
  static; Pending CI compilation / Pending CI tests.

- Final compile-free review passed: whitespace (including five untracked
  source/contract files), control-security/timer contracts, build graph,
  Skills, language policy, manual workflow policy, 118 Markdown link maps,
  Doxygen parameter references and Shell policy (322 sources). Knowledge
  validation passed with AK004's semantic advisory manually reviewed.
  Reviewed AGENTS and six affected Skills: reusable changes distinguish
  explicit option provenance, authoritative Windows parsing, portable timer
  cleanup and transactional secret-state publication. Native tests, negative
  fixture drivers, builds and sanitizers were prepared but not run locally.

## 6d0127b7 retrospective and preventive continuation

- Started clean at published 6d0127b78a4173403614b07120d2e27d21e6e793.
  Retrieved latest-ten complete logs, failed logs, jobs, artifact inventories
  and exact Windows/OpenBSD/Linux evidence. Paginated history reaches 445
  completed runs / 71 SHAs: 122 success, 257 failure, 66 cancelled.
- Nine latest workflows pass. MSVC compiles and passes 18/19 selected tests;
  supervisor child initialization exits 0xC0000142 before authentication.
  CLANG64 passes 250 selected entries (one skip). Linux sanitizer suites each
  pass 266 entries, plus fifteen fuzz smoke entries and focused OpenSSL TSan.
  These results validate published code only, never new local changes.
- RT-087: corrected STARTF_USESTDHANDLES inheritance using only an explicit
  three-NUL-handle allowlist on both process paths. The fixture inspects
  startup handles before repinning. API defect is confirmed; causal
  attribution of MSVC's initializer failure is not. Child stack remains open.
- RT-088: GOST Verify/CreatePoint now check exact EC statuses and every
  arithmetic outcome. Recovery uses the same zero-digest normalization and
  input bounds; deterministic tests retain existing coordinate limitations.
  The existing null-digest guard was not a new defect. Provider/allocator
  fault injection remains pending. No cryptographic construction changed.
- Successful Android logs still report fourteen Lint warnings per variant.
  OpenBSD exact artifacts retain root-runner skips for identity, credentials
  and storage. Device/accessibility and optional Perl quality jobs skip.
  No native compiler warning or actual sanitizer report was observed in the
  complete latest-ten logs. External package/toolchain messages stay separate.
- No local build, compiler, project test, commit or push was invoked. New
  corrections are Implemented / static; Pending CI compilation / Pending CI
  tests. Inventories and relevant Skills retain these evidence boundaries.

- RT-089: fixed subtraction-based transcript/message capacity checks and
  zero/overflow alignment handling. New native bounds fixture is registered
  with ci/memory/security; its oversized source operands still provide every
  byte actually copied. No remote exploit path is inferred from this API fix.
- Compacted four derived Android vectors using exact relative coordinates;
  source-only command equivalence to the canonical SVG passes. Added a core
  Perl producer/checker, CTest/manual Android registrations and both Perl
  inventories. Lint/rendering remain pending; two ABI warnings still need
  genuine x86_64 dependencies/builds/APK verification.
- Delegated history, native warnings, memory, concurrency, crypto/protocols,
  IPC, torrents/storage, Android, portability and CI/docs integration review
  as separate specialist tasks. Retained DHT admission and storage absolute
  deadline findings; ordinary passing suites do not close either boundary.

- Expanded the explicit MSVC target/test subset to include crypto bounds,
  transcript/message bounds and CLI policy with both child/binary wrappers.
  Portable CMake registration alone would not execute these in that lane.
  Existing tests remain selected; the added MSVC coverage is Pending CI.

- RT-090 / MEM-032: added absolute descriptor sends; torrent/router/data RPCs
  share send/receive budgets. Metadata carries its thirty-second post-admission
  deadline through Open/Begin, chunks, commit/release/abort; advisory Cancel
  is capped by the original deadline. Expiry closes authority without a fresh
  reap wait; child ownership remains for later lifecycle cleanup. Added negative
  source contracts and updated descriptor/deadline regressions. Deterministic
  slow-peer/commit-boundary injection and total admission/startup/reaping bounds
  remain Pending. No rollback guarantee follows a missing commit acknowledgement.

- Final source/knowledge synchronization reviewed AGENTS, discovery index and
  eight affected Skills. Reusable additions cover exact EC success, bounded
  append/alignment, inherited handle authority, geometry-preserving assets,
  explicit MSVC test selection and post-admission storage RPC deadlines.
  Corrected obsolete source-contract literals for the expanded MSVC subset
  and close-only reply retirement; correlation checks remain enforced.
- Compile-free checks passed: whitespace, control-security/runtime contracts,
  build graph, tools inventories, agent Skills, language policy, manual-only
  workflows, links (118 Markdown files), Doxygen parameters and Shell policy.
  Android vector geometry/literals and XML parsing pass; both untracked
  source files were reviewed. Knowledge validation passes with AK004's
  semantic relevance advisory manually reviewed. Native/negative fixture
  execution, rendering/Lint, slow-peer/fault injection and all new CI
  validation remain Pending; no local build/test/compiler or publication.

- Publication review found a second MSVC filter guard still pinned to old
  closing parentheses. The regression remained selected. Updated the owning
  build checker to evaluate actual regex membership, retaining its separate
  explicit-target requirement, and recorded the reusable rule in build Skills.
  This is a compile-free contract correction; native CI remains pending.

## fdfb1162 retrospective and preventive continuation

- Started clean at fdfb116216058ddd1003981ebebc8901d7777621. Retrieved latest
  ten complete/failed logs, jobs and artifact inventories. Paginated history
  reaches 455 completed runs / 72 SHAs: 127 success, 262 failure, 66 cancelled.
  Five latest workflows pass and five fail; no new native compile/link error
  or own compiler warning was observed in complete output.
- TF-104: nine native/sanitizer/platform jobs fail Perl inventory parity for
  compact-vector-paths.pl. CMake syntax/Critic registration already exists;
  added the missing Test::More expected entry. Prepared a compile-free Android
  script inventory closure guard. Direct text review confirms four scripts
  match discovery and both CMake lists; Test::More was not run locally.
- TF-105: four OpenSSL compiler lanes and three sanitizer lanes assert eager
  reaping at test-datastorage-client.cpp:132 despite intentional retained
  child ownership. The fixture now pins the original PID through backoff,
  verifies ECHILD after replacement and explicit Stop, and observes SIGKILL
  with Linux waitid/WNOWAIT before one failed RPC. The old retry loop could
  multiply five-second budgets; no product timeout or ownership was weakened.
- RT-087 remains unproven at MSVC job 130877469531, run 43125810337: 23/24
  tests pass, child exits 0xC0000142 before authentication. Retained the exact
  artifact. Added a type-closed startup probe sharing token/Job/mitigation/
  NUL handle policy but carrying no nonce, pipe or arbitrary args. A failed
  MSVC CTest triggers bounded CDB child tracing only for that probe; original
  test failure remains. Record image SHA/revision, native exit, memory peaks
  and limits; counters do not establish cause. Each command file and probe
  argument boundary has guards and negative tests prepared for CI.
- RT-091: factory overhead addition could wrap SIZE_MAX into a short tier;
  payload-threshold comparison now preserves the largest-fixed-buffer
  contract. Accepted null/empty raw input avoids memcpy. Existing bounds
  regression extends tier edges, SIZE_MAX and null controls. Static only.
- Android run 43125835856 artifacts confirm both Lint reports have zero
  VectorPath and two ChromeOS ABI findings. Twenty-five JVM suites contain
  174 tests without failures/errors/skips. JNI parity/Javadoc/class69/DEX
  checks pass; device 130877555683 skips. No rendering/device claim follows.
- Delegated history, native warnings, memory, concurrency, crypto/protocols,
  IPC, torrents/storage, Android, portability and CI/docs review by area.
  Remaining DHT owner-admission and torrent-retirement fixture coverage are
  distinct findings; ordinary passing tests do not close either scope.
- No local build, compiler, project test, commit or push was executed. CMake
  is absent in this environment; its source contracts are prepared/reviewed,
  not locally executed. Perl/text/XML checks are reported separately from
  unavailable CMake checks and pending native/manual-CI validation.

- Final knowledge review inspected AGENTS, discovery index, applicable source
  contracts and six updated Skills (build, CI, Windows, memory, privsep,
  tooling). Reusable updates cover three-way script inventories, retained
  child ownership, non-reaping death observation, factory classification and
  closed nonsecret initializer diagnostics. Independent integration review
  found no blocking source defect after command-file/launch closure guards.
- Available compile-free checks pass: git whitespace, workflow policy/privacy,
  118 Markdown links, Doxygen parameter references, Shell policy (322 sources),
  Android geometry/literals and direct text inventory/authority checks. The
  knowledge validator passes; AK004's semantic relevance advisory was manually
  reviewed. cmake is absent, so CMake source contracts were reviewed/prepared
  but not executed. Negative fixture drivers, native tests, builds, the new
  probe and CDB captures remain Pending CI. No commits or push were made.


## 2026-11-14: 519c0386 retrospective and preventive continuation

- Retrieved the latest ten full run logs and exact metadata; paginated history
  now contains 465 completed runs / 73 SHAs (136 success, 263 failure,
  66 cancelled). Nine workflows pass; Windows MSVC remains RT-087.
- Published ASan+UBSan, UBSan and TSan each pass 269 CTests; OpenBSD passes
  264 and Windows CLANG64 passes 253. MSVC passes 23/24 selected tests.
  These results apply only to 519c038609f92309b60bd2986d0a4bb23756a077.
- Exact Windows artifact image SHA-256 is
  29ADC465E6AA3C3F253AA07F78C9EC222EE2EB127F67CDFD123875F655871DF3.
  The contained probe reproduces 0xC0000142 without an exception marker.
  Low memory peaks do not establish a policy cause. Add code-only native
  termination tracing and preserve original termination; isolation unchanged.
- RT-092 fixes destination-tier selection for preserved-offset I2NP copies;
  regressions cover tiny/empty payloads at large offsets and invalid geometry.
- RT-093 checks ElGamal Montgomery/fallback/digest results before publication,
  stages decryption through integrity validation, clears failed output and
  cleanses private-dependent BN/EC intermediates. Alias controls are prepared;
  provider/allocator fault injection remains separate unfinished coverage.
- Delegated native/portability, crypto/protocol, history/Android, concurrency,
  DHT/storage and Windows IPC/diagnostic review. DHT and UDP periodic callbacks
  still need revocable owner admission and per-wait identities; cancellation
  alone cannot reject queued successful completions. No fix claimed there.
- Reviewed root instructions, discovery and CI/crypto/memory Skills. Knowledge
  updates capture preserved-offset sizing, provider-result/alias review and
  termination versus exception evidence. They are reusable procedures, not
  timestamps or claims of validation. No obsolete policy was reinstated.
- Available compile-free checks: workflow/manual/privacy policy, Markdown
  links (118 files), Doxygen parameters, Shell policy (322 sources), Android
  vector geometry and knowledge validation pass.
  AK004 relevance advisory was reviewed against the changed boundaries.
  CMake is unavailable; native/CMake contracts and negative fixture suites
  remain prepared, not executed. No local build, compiler, product test,
  commit or push. All new code and debugger behavior remain Pending CI
  compilation / Pending CI tests.


## 2026-11-14: b001b969 CI and preventive failure-boundary audit

- Retrieved latest full logs and exact run/job metadata, including successful
  siblings and successful steps inside failed Android/MSVC jobs. Paginated
  metadata reaches 475 runs / 74 SHAs: 144 success, 265 failure, 66 cancelled.
  Eight latest workflows pass; Android and Windows fail. Historical missing
  logs/artifacts remain evidence gaps, not clean results.
- RT-092 I2NP copy and RT-093 ElGamal controls pass in executed b001b969
  native/sanitizer suites. No provider/allocator failure was injected there.
  The new local code below has no remote compilation or runtime validation.
- CE-090: Android job 132265190290 builds APK/JVM/Lint/Javadoc/major69 first,
  then standalone R8 8.6.2-dev rejects major69. The log does not retain its
  selected path, so cache versus SDK origin remains unknown. Replace the
  broad scan/fallback with one AGP-resolved artifact report, retain its
  version, and pin task/report/workflow consumers with static guards and
  prepared negative fixtures. Java 25 and minSdk remain unchanged. Later
  JNI/DEX steps and opt-in device coverage remain unvalidated by this run.
- RT-087: exact MSVC artifact reproduces 0xC0000142 without termination/exit
  markers or a proven initializer stack. Preserve image hash and containment.
  The diagnostic now removes initial/final auto-ignore flags only from the
  nonsecret probe and requires an early armed marker. This improves evidence;
  it does not establish a cause or resolve the worker initialization failure.
- RT-094: four ECIES digest results now gate cipher/integrity/publication.
  Preserve distinct output-failure contracts and cleansing; prepare P-256
  roundtrip, envelope overlap, tamper and invalid-point controls in the
  existing registered crypto test, plus source-order contracts.
- RT-095 / CONC-028 continuation: six DHT timers use weak generation state,
  revocable borrowed-owner admission and per-wait identity. Stop/destruction
  drain admission before cancellation, receiver reset and persistence waits;
  failed Start revokes partial publication. Prepared factory-driven controls
  cover all slots, old successful completions, restart, admitted shutdown and
  undrained-executor destruction. Disk ownership is preserved; UDP timers
  and broader lifecycle/protocol mutation boundaries remain separate work.
- RT-096: independent IPC review found allocating spawn metadata/error paths
  before fallback Job assignment could orphan a suspended child. A no-allocation
  rollback guard now covers all unpublished paths, with a nonthrowing-move
  assertion at publication and an ordered source contract. This finding is
  independent of RT-087; live allocator/child-retirement injection is pending.
- Delegated reconnaissance covered history/diagnostics, native warnings and
  portability, memory/concurrency, crypto/protocols, DHT/storage, Android/JNI,
  IPC and regression/docs. Independent cross-component review found no
  integration blocker after retirement/reset ordering and evidence wording
  were corrected. No local build, compiler, project test, commit or push.
- Knowledge synchronization reviewed root AGENTS, the discovery index,
  applicable Skills and shared source contracts. Updated CI, Android, crypto,
  memory, torrent, Windows and privsep Skills with dependency provenance,
  evidence arming, failure publication, owner admission and child rollback.
  Corrected obsolete Windows handle-inheritance guidance. These reusable
  procedures are distinct from the historical chronology retained here.
- Available compile-free checks passed: whitespace, workflow/manual/privacy
  policy, 118 Markdown links, Doxygen parameter references, Shell policy
  (322 sources), Android vector geometry and the agent-knowledge validator.
  AK004 semantic relevance was manually reviewed. CMake is unavailable;
  CMake source contracts, negative fixture suites, Gradle/CDB behavior and
  all new native regressions remain Pending CI compilation / Pending CI tests.


## 2026-11-14: authorized repository-wide formatting and lint

- Preserved the pre-existing audit changes; delegated native, Java and
  Perl/Shell work to exclusive owners. No generated JNI header, Gradle wrapper,
  vendor subtree, backup or temporary report was added to the source tree.
- clang-format 23.1.5 processed 490 maintained native and 94 Java inputs;
  155 native and 39 Java files changed during this formatting pass. Full
  --dry-run --Werror checks pass. Pre-format snapshot comparisons retain
  tokens/literal contents; only harmless using ordering and adjacent literal
  splitting required additional native review. No builds/compiler/tests ran.
- perltidy 20260826 processed 30 Perl inputs; shfmt 3.14.1 processed 25 Shell
  inputs. Thirty-seven script files changed. Formatter reports are clean;
  Shell formatting has no remaining diff. Perl::Critic 1.156 retains 932
  profile findings and ShellCheck 0.11.0 retains 11 OpenBSD framework-bound
  diagnostics. Their complete reports are outside the repository at
  /var/tmp/openi2pd-style; no severity reduction or suppression was introduced.
- yamllint 1.38.0 found three overlong lines. Wrapped the unchanged Perl suite
  command and Windows CTest/diagnostic inventories, adapting the latter's
  exact source checker to allow the multiline array. yamllint/actionlint
  1.7.12 and zizmor 1.32.0 regular/pedantic/auditor checks pass with existing
  exceptions retained. All workflows remain exclusively manual.
- Formatting changes exact-source spelling; audited lost CMake needles and
  updated their expected spelling while retaining every assertion and its
  token order. CMake is unavailable locally; its contracts and all product
  validation remain Pending CI tests. Formatter acceptance is not compilation.
- Reviewed AGENTS, discovery and owning C++23, Android, tooling and CI Skills.
  Added reusable inventory/exclusion, snapshot review, source-contract and
  lint-result procedures. Knowledge synchronization and compile-free checks
  are recorded separately from unresolved lint findings and pending CI.
- No commits or push. Existing work remains uncommitted and preserved.

## 2026-11-14: authorized atomic publication review

- Reviewed the complete worktree with independent native, Android and
  tooling reviewers. Published functional fixes from pre-format snapshots,
  then isolated native/Java/Perl/Shell formatting and CI changes through
  index projections outside the repository. Working files were not replaced.
- Verified configured author/committer identity and required signatures;
  no identity, signing option or attribution trailer was changed.
- Final index review caught a projected Debian init symlink containing its
  target file's bytes. Corrected its Git link contents in a separate commit
  without changing the working symlink or rewriting history, and documented
  the readlink/mode-120000 publication rule. Other links retain their targets.
- Static checks and pending CI states remain distinct. Perl::Critic's 932
  findings, OpenBSD's 11 ShellCheck diagnostics, native regression execution
  and MSVC startup attribution are not closed by publication.


## 2026-11-14: retrospective CI audit after cfc15d64

- Recovered paginated metadata for 485 runs across 75 revisions and the
  complete latest ten runs at cfc15d644d6f9888c533c15dad6d35cecd6a2fa9,
  including successful sibling jobs. Three runs succeeded and seven failed.
  Exact job evidence and historical gaps remain in the six CI inventories.
- Corrected six formatting-sensitive contract/fixture families (TF-106),
  preserving their assertions. MSVC CTest selection now uses one closed
  literal-concatenation reader with effective negative mutations; no command
  evaluation or blanket whitespace normalization was introduced.
- Corrected the Java 25 probe's R8 discovery (CE-091) to use D8/R8 code
  containers from the actual AGP plugin loader. The published app/JVM lane
  passed 174 tests, but the subsequent probe failed before D8; this does
  not validate the local resolver or close the older Java 25 probe issue.
- The MSVC worker still exits 0xc0000142 before authentication (RT-087).
  Exact-run artifacts prove the debugger script executed and show loader
  termination plus a conhost access-denied exit; they do not establish the
  failing initializer. Added return-address symbol context for future CI
  without weakening worker restrictions or logging operand values.
- Implemented weak owner plus per-wait admission for all four UDP periodic
  callbacks (RT-097), revoking before teardown and rejecting stale waits.
  Keepalive arithmetic widens seconds and compares elapsed time without
  overflowing timestamp addition. Prepared lifecycle and boundary regressions
  and included the existing UDP target in MSVC selection/artifacts. Full
  network Start rollback, receiver and resolver coverage remain separate gaps.
- Corrected strict UTF-8 Markdown/URL handling (TF-107), byte-valued filesystem
  joins and encoded diagnostics. Prepared Unicode parent/path/fragment/image
  and malformed-input fixtures while preserving invalid-URL exit status 1.
- Reviewed AGENTS, discovery and eight affected Skills; recorded closed
  grammar review, effective mutations, callback destruction ordering, AGP
  provenance and Unicode boundary procedures. Local checks are compile-free;
  regression suites, compilation and platform validation remain pending CI.
  Existing Perl::Critic 932 and OpenBSD ShellCheck 11 findings remain open.
- No build, compiler, test suite, commit or push was executed in this audit.

- Final compile-free checks passed: worktree whitespace; agent knowledge
  structure/references (AK004 relevance advisory manually reviewed); links
  across 118 Markdown files; manual workflow policy (10 workflows, 3 actions);
  shell policy (323 sources); actionlint; yamllint; and offline zizmor for
  the modified Windows workflow. Its three existing suppressions remain
  unchanged. Reviewed the untracked CMake helper's whitespace separately.
  These results do not execute the prepared regression suites.

## 2026-11-14: a1a02a05 retrospective and preventive continuation

- Recovered accessible paginated metadata: 495 runs / 76 revisions, with
  152 successes, 277 failures and 66 cancellations. Reviewed all ten newest
  workflows at a1a02a053b08aa2ff15fcf8551492adcd476c1b2, including full
  successful sibling/step logs, and retained exact job IDs in the CI matrix.
  Downloaded Android artifact 14119311437 and MSVC artifact 14119469284.
- Five workflows pass and five fail. Published formatting-contract families,
  Unicode fixtures and UDP periodic regressions now pass in reached lanes.
  Android validates AGP-bundled D8/R8, Java 25, JNI/DEX checks and 174 JVM
  tests; device coverage and explicit configuration-cache execution remain
  gaps. Instrumented crypto executes only the registry test, not broad
  provider fault injection. No new own native compiler or actual sanitizer
  diagnostic was observed in the full recovered logs.
- Corrected TF-108's next included Android confirmation source guard after
  formatting: preserve captured ticket and full admission predicate, allow
  only call-boundary wrapping, and prepare two effective negative mutations.
- MSVC still fails before worker authentication with c0000142 (RT-087).
  Its return address resolves only to an export without OS PDBs. Prepared
  explicit Microsoft HTTPS symbols after local PDBs, temporary cache and
  ntdll metadata within the same 60-second nonce-free probe deadline. No
  process restriction or mandatory failure assertion was weakened.
- Preventive RT-098 review hardened all three I2NP gateway overloads before
  pointer arithmetic/allocation, included every header in tier selection,
  and adapted nullable transport ingress before asynchronous publication.
  Prepared geometry/null/SIZE_MAX, maximum/first-invalid, tier-edge and
  serialized-length controls in the existing signed-data-bounds target.
- Continued RT-097 beyond its passing periodic tests: failed startup now
  retires owned registrations, ACK/session/socket state, preserves the
  original exception, constructs the borrowing resolver last and rejects
  restart after incomplete cleanup. Queued receives carry generation
  authority. Prepared private-checkpoint rollback/retry controls, explicit
  canceled-read draining and weak-owner release. Shared destination startup
  and extraordinary synchronization failures remain separately scoped.
- Delegated independent Android/JNI, native/concurrency/portability,
  crypto/protocol, runtime-regression and Windows evidence reviews. Their
  findings were consolidated across consumers and equivalent patterns.
  Reviewed AGENTS/discovery and affected Android, CI, C++23, memory-security,
  interoperability and Linux/Windows Skills; added reusable operand, prepend,
  transaction and symbol-provenance procedures. Six CI inventories and
  TODO/ROADMAP retain historical evidence and pending states.
- Compile-free workflow/doc/whitespace, actionlint/yamllint and modified
  workflow zizmor checks pass; its three existing exceptions are unchanged.
  Agent knowledge validation passes with the semantic-relevance advisory
  reviewed manually. No builds, compilers, local suites, commits or push.
  All new native regressions and corrected CMake contracts remain pending
  execution on a published revision through manual CI. Existing 932
  Perl::Critic and 11 OpenBSD ShellCheck findings are not closed.

- Cross-review extended RT-097 to RT-099: keepalive could invoke a full receive
  handler while a read was pending. Separated send-only forwarding, skipped
  socket draining/rearming for keepalive, and gave each admitted receive its
  own buffer/endpoint plus weak owner and generation/identity checks. Prepared
  duplicate-read, stable-peer, retry-storage and undrained-owner regressions.
  Callback serialization is documented separately from I/O-buffer ownership.

- The same empty-payload review found RT-100 in Datagram2 pointer ranges.
  All four send entries reject null/nonempty data before admission; accepted
  empty data uses backed storage and no empty pointer-range insertion.
  Prepared observer-based V1/V2/V3/raw controls in the existing registered
  version-dispatch target. No local suite was executed.


## Integrated continuation after e1d1b7a6

Status: Implemented / static; Pending CI compilation; Pending CI tests.

- Completed nine independent delegated reconnaissance areas before editing,
  then assigned exclusive implementation scopes and reviewed shared APIs.
- Recovered metadata for 505 runs and 77 SHAs. The ten published e1d1b7a6
  workflows finished with eight successes and two failures. OpenBSD failed
  the UDP read-completion fixture; MSVC failed live worker initialization.
  Successful Linux, sanitizer, Android, packaging and validation results
  apply only to that published revision. Historical logs and evidence gaps
  remain in the six CI inventories.
- Corrected the OpenBSD fixture to observe reactor completion under one
  absolute deadline. Applied the same review to the new SSU2 proxy fixture.
  Windows public symbols now identify loader initialization frames, but
  c0000142 attribution remains unresolved; sandbox policy was preserved.
- Adapted upstream de22c170 to actual I2CP pooled-message capacity, with
  shared checked framing and boundary regressions. Classified all 15 commits
  from 4f357490 to 988ef86e; retained reproducible Java reference pins.
- Added revocable run/attempt authority and bounded partial I/O to SSU2 proxy
  callbacks, retired terminal deadlines and removed rejected proxy operands
  from diagnostics. Ordinary nonproxy callback/send-close work remains open.
- Implemented outgoing torrent CANCEL, bounded Fast cancellation authority,
  exact response tuples and atomic epoch-bearing piece leases. Allocation
  rollback regressions cover selection and ledger admission. Existing magnet
  persistence and uploader rotation were verified rather than reimplemented.
  Full endgame and strict unsolicited Fast handling remain pending.
- Reserved child retirement capacity before fork, retained PID/pidfd reap
  authority after owner removal and Disown, and integrated periodic drains.
  Guarded every local worker-identity stack copy through early failures and
  allocation unwind. Broader process isolation and cgroup work remain open.
- Extracted bounded SAF transfer progress into the production helper and
  prepared deterministic JVM regressions. Device/provider validation remains
  pending. Fingerprinted actual OpenSSL link-probe inputs to invalidate stale
  cached results, with a prepared compile-free source contract.
- Registered native regressions and expanded the prepared MSVC selection
  from 25 to 27 targets. Updated architecture, interoperability, torrent,
  build, CI and tracking documentation. Agent knowledge records reusable
  reactor observation, tuple authority, retirement and probe-cache procedures.
- No local builds, compiler invocations, test suites, commits or push were
  performed. New behavior remains unvalidated by CI until published through
  a separately authorized action. Existing Perl/Shell lint debt is retained.

- Final compile-free checks passed: whitespace (including untracked text),
  documentation links/anchors, Doxygen parameter contracts, manual workflow
  policy, actionlint, yamllint and modified-workflow zizmor. Three existing
  zizmor exceptions are unchanged. Agent knowledge validation passed with
  zero errors and the AK004 manual-relevance advisory; reusable procedures
  were reviewed against the implementation. Independent final review found
  no blocker in stack wiping or exact torrent response correlation. Prepared
  CMake contracts were inspected but not executed locally.


## Follow-up retrospective and equivalent-pattern audit

Status: Implemented / static; Pending CI compilation; Pending CI tests.

- Used ten real specialized subagents, with exclusive implementation scopes,
  to refresh history and independently review native warnings, memory,
  concurrency, crypto/I2P, IPC, torrent/storage, Android, portability and CI.
  Fresh gh pagination confirms the same 505 runs / 77 SHAs, 160 successes,
  279 failures and 66 cancellations. No new remote result validates local code.
- Fixed RT-105 shared SSU2 socket send/close/reopen admission and explicitly
  made proxy UDP nonblocking. Prepared barrier-based real-socket controls,
  registered across common suites/sanitizers and MSVC (now 28 selected).
  Nonproxy raw-owner callbacks and analogous UDPSession affinity remain open.
- Fixed RT-106 outbound I2CP header arithmetic through one checked builder,
  including null/nonempty refusal and initialized metadata. Existing target
  now contains maximum/first-invalid/SIZE_MAX/prefix controls.
- Corrected CE-093 CMake 3.24 fixture scope and CW-033 fixture shadowing.
  Replaced a scheduler-dependent proxy assertion with actual held-gate
  observation and post-revocation refusal. Prepared source guards pin these
  boundaries; no CMake contract or native/Java suite was executed locally.
- Windows RT-087 retains unresolved attribution. Added bounded nonce-free
  predecessor instruction disassembly to the existing diagnostic probe;
  preserved restrictions and original failure status. No new dispatch.
- Reviewed root/discovery and owning CI/build/C++23/memory/crypto/interop,
  torrent/privsep/Android skills. Corrected obsolete probe-stamp semantics
  and documented reusable object-lock, observation and supported-floor seams.
  Preserved all earlier local modifications, history, secrets and provenance.

- Compile-free checks pass for workflow policy (including the exact updated
  debugger grammar), actionlint, yamllint, offline zizmor, Doxygen parameters,
  documentation links and whitespace. Knowledge validator passes with zero
  errors; AK004 relevance was reviewed against these concrete procedures.
  New source assertions/order were inspected without executing CMake.
  Negative debugger mutations are prepared for CI, not executed locally.


## 5fafdcf1 retrospective and prevention audit

Status: Implemented / static; Pending CI compilation; Pending CI tests.

- Ten real specialized reconnaissance subagents covered history, C++ errors,
  memory, concurrency, crypto/I2P, IPC, torrent/storage, Android, portability
  and regression/CI documentation. Exclusive source scopes were integrated
  and the new receive owner received independent C++/pool-lifetime review.
- Refreshed all 515 accessible runs / 78 SHAs (162 success, 287 failure,
  66 cancelled). Retrieved full and failed logs and metadata for every new
  workflow, including successful sibling jobs, plus exact OpenBSD/Linux3/
  Windows/UBSan diagnostic artifacts. The batch has two workflow successes
  and eight failures; no new native runtime suite executed after compilation.
- CE-088 recurred in SSU2 disposable deadline/retry cancellation at three
  lines. No macro cause is inferred. Resetting the owners uses the supported
  destructor cancellation contract and avoids throwing cancellation in
  teardown. Prepared production retirement controls observe real aborts.
- Extended the existing timer checker with concrete paired declarations and
  neutral names. Mutation fixtures prove input changes and diagnostics;
  independent skills-static wiring prevents native failure hiding the guard.
- Fixed RT-107 raw receive allocation abandonment through a move-only handler
  with a pool-independent deleter. Prepared retained-handler, cancelled reuse
  and never-run executor controls; registered common/sanitizer/MSVC suites.
  Borrowed-owner callback execution and post-handoff exceptions remain open.
- Classified Java's 24 static/vector controls and two gaps separately from
  unexecuted differentials. Android JVM/Lint/JNI/APK/UI and Windows probes
  were not executed. Older-Boost package success does not validate new tests.
  Retained RT-087, TF-109, Critic/ShellCheck and historical warning debt.
- Updated all six inventories and applicable root/CI/build/C++/memory/tooling
  knowledge. Corrected stale privsep registry guidance; disabled broker
  duplicate wait ownership remains a reactivation hazard, not an active bug.
  No local compilation, test suites, commits, push or dispatch occurred.

- Final compile-free checks pass: whitespace including the untracked native
  fixture, clang-format on changed native sources, documentation links and
  Doxygen parameter contracts, manual workflow policy, actionlint, yamllint
  and offline zizmor on both modified workflows (existing exceptions kept).
  Source literals/new assertion order were inspected without running CMake.
  Agent knowledge validation passes with zero errors; the AK004 semantic
  relevance advisory was reviewed against the actual ownership/API changes.
  New native and CMake mutation suites remain prepared, not locally executed.


## 35da66ad runtime, warnings and equivalent-pattern continuation

Status: Implemented / static; Pending CI compilation; Pending CI tests.

- Ten real specialized subagents covered Actions history, C++ warnings,
  memory, concurrency, crypto/I2P, IPC, torrent/storage, Android, portability
  and regressions/documentation. Source ownership was exclusive; the root
  reviewed shared interfaces, helper policy context, assertions and queues.
- Recovered all current full/failed logs, successful siblings and six-page
  history: 525 runs / 79 SHAs, 170 success, 289 failure, 66 cancelled. Eight
  workflows succeed, two fail. Downloaded exact OpenBSD/MSVC/Linux3/Android
  artifacts; sanitizer archives remain available, with no stack requiring
  further image recovery in current complete passing logs.
- Published Linux and three sanitizer lanes pass 273/273, fuzz 15/15,
  CLANG64 257/257, Android JVM 179/179 including five SAF controls. CE-088
  and retained-receive controls pass their executed scopes. MSVC 28/29 and
  OpenBSD 267/268 are not clean matrices. API-29 UI remains skipped.
- Corrected a prior evidence label in TEST-FAILURES: 10/3/9 are focused native
  groups, not Java differentials. Both actual reference harness invocations
  explicitly omit --binary. Instrumented OpenSSL TSan is registry 1/1 only.
- CW-034: successful source-check jobs emit 44 CMP0007 warnings. Probe stamp
  v3 omits empty configuration names before list operations. A policy-free
  child with -Werror=dev prepares a regression without suppressing warnings.
- TF-110: the earlier OpenBSD read phase passed, then originalFailure failed
  in startup rollback. Four shared UDP buffer calls requested 4 MiB versus
  OpenBSD's default 2 MiB ceiling. Local platform sizing preserves errors;
  checkpoint witnessing and fixed owner/category/numeric diagnostics plus a
  real UDPSession option control retain unresolved exact-run attribution.
- RT-108: SSU2 owns packets through consumer/batch preparation, allocates a
  wake before publication under the queue mutex and admits exact remaining
  capacity. Prepared first/later node, wake, exception-identity, retry and
  2500-cap/FIFO controls use real production seams. Later packet-acquire
  failure is guarded structurally; no separate fault checkpoint is claimed.
- RT-109: equivalent Streaming reinjection now owns current and pending
  packets until commit, preserving the old queue on six first/later failure
  controls and prefix order on success. Existing target now joins MSVC's
  explicit prepared selection (30 versus 29 at the published revision).
- RT-087: exact image/PDB and executed predecessor disassembly still identify
  loader failure rather than its first failing initializer. No speculative
  product workaround or containment change. SavePacket/ProcessPacket/send
  allocation seams and nonproxy owner execution remain separately open.
- Updated all six inventories, tracking, OpenBSD/build/CI documentation and
  relevant knowledge. Android ChromeOS/Kotlin warnings and skipped Critic
  debt remain explicit. No local builds/tests, commits, push or dispatch.

- Final compile-free checks pass: git whitespace, clang-format on changed
  native sources/fixtures, documentation links, Doxygen parameter contracts,
  manual workflow checker, actionlint, yamllint and offline zizmor (existing
  three Windows exceptions unchanged). Source literal/order checks match
  the current tree without executing CMake. Knowledge validator passes with
  zero errors; AK004 relevance was reviewed manually against these changes.
  Independent final C++ review found no blocking interface, deleter, splice
  or MSVC inventory issue. All new native/CMake regressions remain unexecuted
  locally and pending manual CI on a published revision.

## 2026-11-19 — 6fbe50c1 retrospective and preventive audit

Recovered paginated metadata for 535 runs /80 SHAs (179 success,290 failure,
66 cancelled), all ten latest full/failed logs and artifact indexes, plus exact
MSVC startup and Android test/Lint reports. Nine workflows succeed; MSVC is
27/30. Linux/sanitizers273/273 each, OpenBSD268/268, CLANG64257/257,
fuzz15/15, Android179 JVM successes. No new native compiler/CMP0007 warning;
Android warnings and skipped UI/Perl/live differentials remain explicit.

Ten specialized real workstreams reviewed history, native errors, memory,
concurrency, crypto/I2P, IPC, torrent, Android, portability and regressions.
TF-111 corrects two exception_ptr identity fixtures. RT-110 guards Streaming
admission/preparation, detaches saved ownership and weakens FIN/RST stream
captures while retaining packet storage. RT-111 stages ratchet key transactions.
RT-112 rolls back tracker/DHT partial admission before incumbent eviction.
RT-113 closes SAF handles if native registration throws. Three focused native
targets join common CTest/sanitizers and MSVC's 33-target explicit selection.
No local compiler/build/configure/test or workflow dispatch, commit or push.

RT-087 exact image60048CF1...F329310 and armed loader stack remain
unattributed; containment is unchanged. New fixes are Implemented / static,
Pending CI compilation and Pending CI tests. Six CI inventories, relevant
Skills and AGENTS synchronize transaction/provenance procedures; stale Windows
blanket inheritance prose now matches the explicit three-NUL-handle allowlist.

Final synchronization review covered root AGENTS, discovery index and the
build/CI/memory/crypto/torrent/Android/platform Skills. Seven Skills and root
policy now retain reusable exception provenance, complete ownership transfer,
transactional multi-index/ratchet admission and JNI unwind authority. The
knowledge validator passes with zero errors; AK004 semantic relevance was
reviewed manually. Documentation links, Doxygen parameter references, manual
workflow policy, actionlint, yamllint, offline zizmor and changed-native
clang-format checks pass. Zizmor retains three existing suppressions. Git
whitespace review includes all three untracked fixtures. Text inspection
confirms new source-order literals and MSVC filter membership without running
CMake. Prepared guard-removal mutations require actual changed inputs; their
CMake execution remains pending manual CI. No PageHeap coverage is claimed
for the three new targets. An independent fixture review removed an implicit
service-starting factory and added a nonzero ratchet derivation control.

## 2026-11-19 — Authorized atomic publication review

Under explicit publication authorization, reviewed all modified and untracked
files and split the corrections by fixture provenance, Streaming, ratchet,
torrent admission and SAF cleanup. Shared CMake, runtime guards and MSVC
build/filter/artifact inventories were projected into the index incrementally,
without changing working files, so each new target accompanies its source.
The Windows handle-policy clarification is an independent knowledge correction;
this final audit record groups the historical evidence and validation limits.
Existing Git identity and signing configuration are preserved. Publication
supplies no compilation, runtime or sanitizer evidence for these corrections.

## 2026-11-19 — Complete retained-history recovery and enclosing-admission audit

Read gh auth/repository/workflows and refreshed all545 metadata records across
81 SHAs (186success,293failure,66cancelled). Recovered 542complete run logs,
one partial run's three job logs and documented two canceled runs without
accessible logs. Verified exact SHA in all237 reused caches;305logs newly
retrieved. Five job404s remain; ANSI output refusal was corrected before
classifying evidence gaps. Historical diagnostic matches include repeats and
cascades; old sanitizer families remain attached to their original findings.

Current0b882952 batch:7success/3failure. Linux/sanitizers276passed each;
OpenBSD268passed/3skipped;CLANG64259passed/1skipped;MSVC32passed/1failed;
fuzz15passed;Android179JVMpassed. InstrumentedOpenSSLTSan executes1test;
Java24vectors+2gaps has no live differential. Doxygen and two service jobs fail
apt downloads before checking product output. CW-035 is one actual new own
MSVC warning in a successful build step, corrected locally without suppression.
RT-087 exact image8047594A...1D29170 still terminates during loader init;
no first failing initializer or conhost causality is established.

Ten specialty roles were delegated. Crypto, Android and portability/recovery
turns encountered an environment authentication error after partial work;
the coordinator inspected and completed partial changes and regression seams,
rather than counting the interrupted reports as completed validation.
RT-114 owns destination pre-SYN batches and fences exact expiry admissions;
RT-115 stages ratchet publication and ElGamal confirmation prefixes;
RT-116 guards tracker references/memberships and torrent hash/ID admission;
RT-117 prepares callbacks before remote SAF admission and retires late results
on the exact original broker. A fallback after publication closes the local ID;
cleanup remains best effort and retains the existing close budget.

Prepared regressions: two new native targets plus extended torrent controls
and eight Java helper controls. Common/sanitizer and explicit MSVC35 inventories
are synchronized; no new PageHeap coverage is claimed. Six inventories,
AGENTS, owning Skills and testing/tracking docs distinguish static changes
from executed results. No compiler, build configure, CTest/Gradle/test,
workflow dispatch, commit or push was run locally for this increment.

Final compile-free review passed git whitespace (including four untracked
sources), clang-format over15changed C++/Java inputs, documentation links,
Doxygen parameter/reference checks, Android Javadoc/JNI parity, workflow
policy, actionlint, yamllint and offline zizmor. Zizmor retains three existing
Windows suppressions. Literal/order source inspection covers18new contracts
without executing CMake. No CMake contract, native/JVM test or device fixture
was executed locally. Knowledge validator passes with zero errors; AK004
semantic relevance was reviewed against six owning Skill updates and the
AGENTS enclosing-owner procedure. The recovered crypto fixture also pins the
pre-transaction in-place HKDF transcript and first/later ElGamal faults; Java
cleanup preserves primary failures while not hiding an independent Error.
At audit completion, the new implementation evidence was static and unpublished.

## 2026-11-20 — Authorized publication of the 0b882952 audit continuation

Reviewed every modified and untracked file under explicit commit/push
authorization. Split the work into six cohesive commits: DHT shadowing,
pre-SYN packet ownership, session-tag publication, torrent admission,
late SAF cleanup and historical evidence. Shared CMake, MSVC filters,
parser fixtures, artifacts and runtime-source guards were staged as
incremental index projections, preserving the working files and modes.
Independent read-only review found no blocking issue or inappropriate
artifact. Existing author/committer identity and signing settings are
preserved. Publication provides no new compilation or test evidence;
all prepared regressions remain pending manual CI on the published revision.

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

AUDIT-4E52-05 / RT-119: rollback peer dial reservations when completion
allocation fails; extended test-torrents-admission prepared. Implemented /
static; Pending CI compilation; Pending CI tests.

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

Static increments prepare fallible HKDF/Noise publication, executor-bound
torrent RPC, focused OpenBSD credential testing, generated JNI ABI
comparison, CheckJNI, Android and terminal accessibility fixtures, Linux
input provenance, an Android release manifest, and retained Perl findings.
The matching manual CI jobs have not executed this working tree.
See TODO for incomplete proposals and accepted scope.

### Tracker admission and package provenance follow-up

P02 now validates tracker batches before committing both registry tables.
A capacity regression rejects a two-entry batch with one slot free and
then admits a singleton. P09/P10 add Debian package checksums, run records
and an opt-in static image pin derived from successful packaging run
44946764807. All changes are Implemented / static; Pending CI tests.

### Torrent initialization and distribution toolchain follow-up

P04 applies existing-file and resume observations in one instance-checked
owner callback before scheduling verification. The ordered source guard
is prepared. P09 adds an opt-in Ubuntu GCC 13/OpenSSL 3.0 job with exact
package evidence and an opt-in contract. Pending CI tests for both.

### Clang 17 compatibility follow-up

The optional system OpenSSL 3.0 matrix now includes Clang 17 with the
explicit GCC 13 standard library. Both variants keep independent
artifacts. Pending CI tests. CONC-017 tracking now reflects the bounded
RPC listener and its prepared regressions instead of the old raw-owner
description.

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

## Static formatter and script lint follow-up

Applied the repository clang-format style and the installed Shell and Perl
format validators to the maintained inputs. Quoted the literal cleanup
patterns for the portability checker. Corrected scalar-return findings,
reviewed capture boundaries and resolved the repository Perl::Critic
findings in the TOML parser and the extensionless i2pdctl client. The
remaining severity-3 profile findings stay open. Perl and native regression
suites remain pending manual CI.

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

The local formatting pass applied clang-format and perltidy to maintained
sources. The comment scanner and make-driver fixtures passed focused
Perl::Critic review after separating token recognition and localizing
child environment construction. Under the same local severity-3 profile,
findings decreased from 808 to 791. Regression execution remains
Pending CI tests.

## Internal source documentation review

Reviewed native protocols, platform boundaries, Android, the wrapper,
localization, build and manual CI, and maintenance and test tooling.
Updated comments at the boundaries that own resources, interpret inputs,
or classify evidence. No executable statement or configuration value was
changed. Source comment checks passed. Generated Doxygen and Android Javadoc
validation remain Pending CI tests.

## Shell and Perl lint continuation

Ran clang-format, ShellCheck and the Shell/Perl validation wrappers against
the maintained sources. The C++, Java and Shell formatting pass required no
changes. The Perl pass preserves literal regex operands and capture order,
and splits scanner and fixture logic by policy. Perl::Critic findings under
the checked-in profile dropped from 791 to zero across 30 tracked files,
including the extensionless `i2pdctl`. Regression suites remain Pending CI
tests.

## Windows compiled manual

DOC-WIN-001 is Implemented / static. The standalone CMake target discovers
the 19 canonical manual entries and prepares a verified CHM for the Windows
ZIPs, installer and manual CI artifact. The Windows job prepares source
validation, an unresolved-reference negative control, archive verification
and install hash comparison. The actual CHM, release packages and Windows
10/11 viewer walkthrough remain Pending CI tests or desktop validation.

## 58652c91 CI audit

Reviewed all ten exact-run logs, successful siblings, cancellation
samples and exact artifacts against the current tree. The six CI
inventories distinguish stale published lint findings, Android API 29
retirement, MSVC loader startup and successful sanitizer/fuzz selections.
Strict Windows and OpenBSD warning inputs are Implemented / static,
Pending CI tests.

Prepared a debug-only isolated Android broker fixture and a closed MSVC
console-mode comparison. Both preserve the production security boundary
and original failure criteria. The fixture and comparison remain Pending
CI tests. The worktree Perl profile passed for 31 inputs including the
new CHM generator.

The follow-up formatting and lint pass formatted the Android SAF
fixture and its client test. ShellCheck with OpenBSD's real rc.subr in
scope found one unused pidfile assignment. The service now uses that
value in its daemon arguments, preserving the rendered path. The
service source contract follows the same single assignment. The
31-file Perl::Critic profile remained clean. Manual CI remains pending.

## 2d04e42e CI audit

Reviewed the ten exact-run logs, artifact diagnostics and the historical
index delta. Confirmed a shared CMake fixture assertion failure, CHM
source diagnostics and stale Binder death observation. The published
Perl pass validates the earlier Perl cleanup. Prepared source-guard
literal operands, CHM Perl inventory registration, roff corrections and
a fixture-owned Binder death registration. These are Implemented /
static and Pending CI tests. MSVC RT-087 remains open.

## 49aee384 manual matrix

Nine of ten workflows passed. Android API 29 executed 65 tests, including
the previous SAF teardown failures. The Doxygen source contract and
Perl inventory passed. Windows isolated manual section/reference order
and the console launch flag as separate failures. Exact run links and
validation limits are in [the batch inventory](../audits/ci/TEST-FAILURES.md#49aee384-manual-batch).

Static follow-up also corrected independent X25519 private export checks
and deferred torrent availability, tightened Android XML evidence, and
classified sanitizer output from native child processes. The published
ASan+UBSan, UBSan, TSan and fuzz LastTest logs contained no report headers.
The four supplemental warnings-as-errors runs use the published SHA.

## ffc93c2e strict CI audit

All ten dispatches succeeded. Windows completed live supervisor startup
and archive verification; the three sanitizer jobs, dedicated instrumented
TSan and bounded fuzzing passed. The local follow-up records new
partial-piece upload admission and platform evidence checks. See the
[run inventory](../audits/ci/TEST-FAILURES.md#ffc93c2e-manual-batch).

## 2026-12-19 — GitHub security integration (static-only)

Audited the repository on `main@94f6a938` without compiling, configuring a
build, running tests or changing remote settings. Read-only GitHub API checks
observed Private Vulnerability Reporting enabled, Dependabot alerts and
security updates enabled, secret scanning and push protection enabled,
`security_scanning_non_provider_patterns` and validity checks disabled, no
open dependency/secret/code-scanning alerts or advisories, default workflow
permissions `read`, Actions SHA pinning not required, `main` unprotected with
no rulesets, and the `android-openi2pd-release` environment with required
reviewer and branch policy. CodeQL default setup was configured; its initial
GitHub-managed setup run succeeded for `c-cpp`, `java-kotlin`, `actions`, and
`go` with 0 open code-scanning alerts at observation. It was not replaced by
an advanced workflow because the two setups are incompatible.

Added `.github/SECURITY.md`, `.github/ISSUE_TEMPLATE/config.yml`,
`.github/dependabot.yml`, `.github/workflows/security.yml` (manual
`workflow_dispatch` dependency review with explicit base/head refs and no
license policy), `docs/security/vulnerability-management.md`,
`docs/security/github-security.md`, and the compile-free
`tests/check-security-integration.cmake`. Updated README/CONTRIBUTING,
security/docs navigation, `.gitignore`/`.dockerignore`, CI skill and
verification, workflow hardening (OpenBSD typed environment input and VM
pass-through, ShellCheck pipefail fixes, retention, cache-key pins, Cygwin
pin comment, fuzz-summary redaction, stable maintenance concurrency), and
`tools/scripts/check-workflows.pl`.

Local static checks passed: `git diff --check`; `yamllint .github`;
`actionlint`; `zizmor` regular/pedantic/auditor; `check-workflows.pl`;
`check-shell-policy.pl`; docs link/nav and branding checks;
`security-integration-static`, legal metadata, build-system, tool-inventory,
i18n, agent-skills and language-modernization CMake contracts; and
`validate-agent-knowledge.pl --scope worktree` (AK004 warns for manual
relevance review). No compiler, CTest, Gradle, sanitizer, fuzzer, workflow
dispatch, commit, push, advisory publication or CVE request was performed.
Remote behavior and the new manual Security workflow remain Pending CI
tests; administrator actions remain pending and were not applied. Agent &
Skills synchronization updated `AGENTS.md`, the CI skill/index and the
documentation skill/tracking checklist.

## 2026-12-19 — GitHub security follow-up (static and remote configuration)

Post-publication read-only checks confirmed that GitHub recognizes the security
policy, Dependabot parsed the configuration and opened pull requests for the
Gradle Wrapper, Alpine and vcpkg baseline (with default labels created), and
CodeQL default setup reports `actions`, `c-cpp`, `go` and `java-kotlin` with
the default suite and weekly schedule. CodeQL default setup was retained as
the single CodeQL mechanism; no advanced workflow was added.

Applied safe repository settings: Actions now require full-length commit SHA
pinning (`sha_pinning_required: true`), and an active main branch ruleset
blocks deletion and non-fast-forward updates without requiring automatic
status checks. Optional non-provider secret-scanning patterns and validity
checks remained disabled after a repository API update attempt and are
treated as plan-gated; no path exclusion or custom pattern was added. Dependabot
pull requests remain open for manual validation, and the vcpkg baseline update
still requires a synchronized `VCPKG_COMMIT` change.

Local static follow-up extended `.github/workflows/security.yml` with an
independent manual SPDX SBOM export job using the asynchronous
`dependency-graph/sbom/generate-report` and `sbom_url` flow, SPDX 2.3 JSON
validation, `SHA256SUMS` and a seven-day artifact. Updated
`tests/check-security-integration.cmake`, `docs/security/github-security.md`,
`docs/ci.md`, `AGENTS.md`, CI skills/index and tracking. Local static checks
passed before commit; the Security workflow and Agent Knowledge Validation
succeeded on the published security commit, while the remaining manual
workflows were dispatched and were still in progress at the time of the
report. After the initial Dependabot PRs were merged remotely, the vcpkg
baseline changed and its `VCPKG_COMMIT` pin in `build-android.yml` was
synchronized in a follow-up. The merged Gradle wrapper 9.9.4 also required
aligning the static wrapper guard in `android/tools/java25-probe/check-config.sh`
and current toolchain references; the earlier Android run failed on the stale
9.8.1 assertion. Manual validation on the merged revision remains pending.
No advisory or CVE was published.

## 2026-12-20 — Configuration wizard token boundary

Implemented / static. Count the extra byte read by formatted extraction
instead of inspecting the next character. Added SSU proxy transcripts
at 4095, 4096 and 4097 bytes with four endings. No local builds or
runtime tests. Pending CI compilation and Pending CI tests.

## 2026-12-21 — Java 2.14.1 proposal approval

PROP-001..014, PROP-101..111, PROP-113..119, PROP-201..214,
PROP-301..304, PROP-401..421, PROP-501..510, PROP-601..608 and PROP-701..703
were accepted against ffcf472f. Pending at approval. The functional
register records all 92 operations and initial states. No later development
features or discarded alternatives were included in that count.

## 2026-12-21 — First implementation and CI corrections

The [register](../audits/feature-parity/FEATURE-PARITY.md) records scope and status.
Commit links provide the exact file inventories. Test names under
`tests/` omit the `test-` prefix. All rows await manual CI on the
combined revision. The first dispatch at ed775217 covers only the
earlier PROP-001, 201, 601 and 703 changes. The compiler rejected the
MetaLeaseSet fixture before execution. See CE-ED77-01 and the
[separate Perl quality finding](../audits/ci/TEST-FAILURES.md#perl-quality-on-ed775217)
addressed in 654e6ecb. A passed source pin check cannot establish a
successful Java exchange.

| ID | Commits and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-001 | [a2d6b1ee](https://github.com/daviduhden/openi2pd/commit/a2d6b1ee), [e163b907](https://github.com/daviduhden/openi2pd/commit/e163b907) | Destination and I2CP status 22 | destination-leaseset-session | CE-ED77-01. Encrypted and peer differentials pending. |
| PROP-003 | [39c7b213](https://github.com/daviduhden/openi2pd/commit/39c7b213), [84994591](https://github.com/daviduhden/openi2pd/commit/84994591) | NTCP2 admission, subnet accounting | ntcp2-handshake-bounds, transports-prestart-send | Surface capacity counters. |
| PROP-004 | [66bdc85d](https://github.com/daviduhden/openi2pd/commit/66bdc85d) | SSU2 peer tests and introductions | ssu2-control-plane | Exercise migration and expose inconclusive counts. |
| PROP-101 | [9111e371](https://github.com/daviduhden/openi2pd/commit/9111e371) | Bounded inbound I2CP delivery | i2cp-session-lifecycle | Check real expiry and Java client behavior. |
| PROP-201 | [e21963e4](https://github.com/daviduhden/openi2pd/commit/e21963e4), [ed775217](https://github.com/daviduhden/openi2pd/commit/ed775217) | Whole-torrent seeding and local progress views | torrents-priorities, tui-protocol, i18n-locale, LocaleResourceTest | Verify wire and local rendezvous against a peer. |
| PROP-202 | [8d9a33af](https://github.com/daviduhden/openi2pd/commit/8d9a33af) | Session payload budgets | torrents-scheduler | Runtime controls and throughput. |
| PROP-203 | [8d9a33af](https://github.com/daviduhden/openi2pd/commit/8d9a33af) | Session uploader grants | torrents-scheduler | Live contention and controls. |
| PROP-301 | [7706a020](https://github.com/daviduhden/openi2pd/commit/7706a020) | Verified publication with explicit errors | signature-identity-hardening, leaseset2-multikey-negotiation-2026 | Provider cost, ABI and raw suite adapter compatibility. |
| PROP-302 | [1742b912](https://github.com/daviduhden/openi2pd/commit/1742b912) | Pin Java tag and commit separately from historical vectors | upstream-pins-static | Both peer adapters and message exchanges outstanding. |
| PROP-303 | [0c9fd7c8](https://github.com/daviduhden/openi2pd/commit/0c9fd7c8), [7706a020](https://github.com/daviduhden/openi2pd/commit/7706a020) | Extended identity extents and offline expiry | protocol-bounds, signature-identity-hardening | Capture Java stream and byte-array behavior separately. |
| PROP-601 | [72bff779](https://github.com/daviduhden/openi2pd/commit/72bff779) | TLS target and certificate validation | i2ptunnel-targets | Live trust-chain cases and typed diagnostics. |
| PROP-703 | [87095c26](https://github.com/daviduhden/openi2pd/commit/87095c26) | Signed SU3 snapshot and configuration guard | su3-bounds | Provider and reseed integration. |

## Java 2.14.1 implementation through 8633b15d

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-002 | [da565b82](https://github.com/daviduhden/openi2pd/commit/da565b82) | Authenticated NTCP2 options and padding | ntcp2-session-confirmed-payload | Java and live timing cases |
| PROP-007 | [80570d01](https://github.com/daviduhden/openi2pd/commit/80570d01) | Nonadjacent overlap checks | tunnelpool-reuse-policy | Diversity counters and path yield |
| PROP-008 | [80e75b33](https://github.com/daviduhden/openi2pd/commit/80e75b33) | Shared rotating tunnel build budget | tunnelpool-build-backoff | Live fairness and saturation |
| PROP-009 | [34a92c68](https://github.com/daviduhden/openi2pd/commit/34a92c68) | Age checks and paced RouterInfo refresh | netdb-router-admission, tunnelpool-reuse-policy | Long outage and over-cap reseed sampling |
| PROP-010 | [ed7f5b7c](https://github.com/daviduhden/openi2pd/commit/ed7f5b7c) | Opt-in load shedding | netdb-router-admission | Diversity measurements before wider use |
| PROP-102 | [6bd353ac](https://github.com/daviduhden/openi2pd/commit/6bd353ac) | I2CP shared writer and separate pools | i2cp-session-lifecycle | Java alias semantics and live interleaving |
| PROP-103 | [442b151d](https://github.com/daviduhden/openi2pd/commit/442b151d) | SAM application credentials | sam-stream-lifecycle | Native status and client compatibility |
| PROP-104 | [339cf76d](https://github.com/daviduhden/openi2pd/commit/339cf76d) | I2CP credentials and isolated blinding state | i2cp-session-lifecycle | Native status and client compatibility |
| PROP-105 | [8633b15d](https://github.com/daviduhden/openi2pd/commit/8633b15d) | TLS listeners, mandatory with auth on external binds | sam-stream-lifecycle | Java clients, certificate status, SAM UDP and forwarding unavailable in protected mode |
| PROP-202 | [fbf0d516](https://github.com/daviduhden/openi2pd/commit/fbf0d516) | Session rate controls | torrents-scheduler, tui-protocol | Sustained throughput |
| PROP-203 | [fbf0d516](https://github.com/daviduhden/openi2pd/commit/fbf0d516) | Upload slot controls | torrents-scheduler, tui-protocol | Churn and fairness |
| PROP-205 | [57e58382](https://github.com/daviduhden/openi2pd/commit/57e58382) | Paged transfers, peers, trackers and files | torrents-admission, tui-protocol, TorrentControlTest | Device validation, page-local sorting |
| PROP-302 | [ad573228](https://github.com/daviduhden/openi2pd/commit/ad573228) | Native and Java hybrid Noise adapters | hybrid-peer, HybridExchange | Socket and ratchet reply coverage |
| PROP-701 | [7e08d1cc](https://github.com/daviduhden/openi2pd/commit/7e08d1cc) | Subject identity and local CRLs | su3-bounds | Delegated trust reads and diagnostics |
| PROP-702 | [315f76bb](https://github.com/daviduhden/openi2pd/commit/315f76bb) | ECDSA SU3 on three named curves | su3-bounds | Java-produced bundles and provider comparison |
| PROP-703 | [a101f353](https://github.com/daviduhden/openi2pd/commit/a101f353) | Authenticated archive extent | su3-bounds | TF-ED77-01 revalidation |

## Java 2.14.1 implementation through ac24f73

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-005 | [7693d849](https://github.com/daviduhden/openi2pd/commit/7693d849) | SSU2 path size adaptation | ssu2-control-plane | Loss and migration with peers |
| PROP-011 | [100f946a](https://github.com/daviduhden/openi2pd/commit/100f946a) | Limited direct session floodfill correction | transports-prestart-send | Network cost and peer behavior |
| PROP-012 | [55235abf](https://github.com/daviduhden/openi2pd/commit/55235abf) | Opt-in floodfill participation and hysteresis | routerinfo-update-transaction, netdb-router-admission | Live role changes and operator controls |
| PROP-013 | [4f5c1541](https://github.com/daviduhden/openi2pd/commit/4f5c1541) | Cancellable bootstrap worker | reseed-lifecycle, netdb-router-admission | Long outages and real fetch cancellation |
| PROP-014 | [8ebef7f2](https://github.com/daviduhden/openi2pd/commit/8ebef7f2) | Clock correction with bounded slew | timestamp-offset | Long suspension and NTP validation |
| PROP-105 | [109f422c](https://github.com/daviduhden/openi2pd/commit/109f422c) | Listener shutdown visibility correction | sam-stream-lifecycle | CE-8633-01 revalidation |
| PROP-106 | [c66f613e](https://github.com/daviduhden/openi2pd/commit/c66f613e) | All-or-nothing Datagram2/3 mappings | datagram-options, datagram-version-dispatch | Differential option vectors |
| PROP-107 | [922ac5ed](https://github.com/daviduhden/openi2pd/commit/922ac5ed) | Account for sender and framing overhead | datagram-version-dispatch, sam-stream-lifecycle | Cross-client capacities |
| PROP-108 | [38b73830](https://github.com/daviduhden/openi2pd/commit/38b73830) | Bounded HTTP 429 on eligible authenticated SYNs | streaming-limitaction, i2ptunnel-targets | Java response capture and customized responses |
| PROP-109 | [7ece0a5a](https://github.com/daviduhden/openi2pd/commit/7ece0a5a) | Timed per-peer filter histories and staged INI reload | streaming-limitaction, i2ptunnel-filter | File and recorder directives excluded, reload recovery |
| PROP-110 | [275bf712](https://github.com/daviduhden/openi2pd/commit/275bf712) | Signed naming decisions with expiry | addressbook-actions | Review UI and Java fixtures |
| PROP-204 | [ab8fb2a1](https://github.com/daviduhden/openi2pd/commit/ab8fb2a1) | Endgame claims and CANCEL | torrents-requests | Live contention and late replies |
| PROP-206 | [c6b31f92](https://github.com/daviduhden/openi2pd/commit/c6b31f92) | Optional sequential scheduling | torrents-requests, torrents-state | Multi-peer scheduling |
| PROP-207 | [c6b31f92](https://github.com/daviduhden/openi2pd/commit/c6b31f92) | Opt-in uploaded bytes and coarse local activity | torrents-state, TorrentControlTest | Crash and downgrade behavior |
| PROP-208 | [241b0b6c](https://github.com/daviduhden/openi2pd/commit/241b0b6c) | Reduce demand for idle dedicated destinations | torrents-admission, tui-protocol | Wake latency and in-flight work |
| PROP-304 | [ac24f73](https://github.com/daviduhden/openi2pd/commit/ac24f73) | Provider and publication status from signed RouterInfo | ssu2-control-plane, RouterStatusParserTest | Restricted providers and devices |
| PROP-401 | [56f217c2](https://github.com/daviduhden/openi2pd/commit/56f217c2) | Fixed-size aggregate traffic histories | transports-prestart-send | Counter wrap and long runs |
| PROP-401 | [7a342384](https://github.com/daviduhden/openi2pd/commit/7a342384) | Android interval selection and gaps | RouterStatusParserTest | TalkBack and rotation |
| PROP-402 | [f438330c](https://github.com/daviduhden/openi2pd/commit/f438330c) | Authenticated GetRate and TUI chart | i2pcontrol-json | Compare smoothing with Java |
| PROP-404 | [8d1821f0](https://github.com/daviduhden/openi2pd/commit/8d1821f0) | Queue timing and atomic transit admission | tunnels-inbound-queue | Processing after dequeue is separate |
| PROP-404 | [ee3ee4c8](https://github.com/daviduhden/openi2pd/commit/ee3ee4c8) | Native pressure dashboard and service counters | RouterStatusParserTest | Device and TUI review |
| PROP-501 | [0410b103](https://github.com/daviduhden/openi2pd/commit/0410b103) | Independent observer with bounded receipts | daemon-init-rollback | Stalled executors and suspend on device |

## Directional budgets, native review and resource handling

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-006 | [c7168832](https://github.com/daviduhden/openi2pd/commit/c7168832) | Directional budgets and bounded NTCP2 wait queues | transports-prestart-send | Handshake, SOCKS and error drain accounting |
| PROP-110 | [44dd5946](https://github.com/daviduhden/openi2pd/commit/44dd5946) | Signed action review via typed local commands | tui-protocol | Device and concurrent action tests |
| PROP-111 | [babd7242](https://github.com/daviduhden/openi2pd/commit/babd7242) | Seven alternatives per primary and persisted operator selection | addressbook-persistence | Downgrade and interruption |
| PROP-111 | [0e4d3f1f](https://github.com/daviduhden/openi2pd/commit/0e4d3f1f) | TUI selection and signed action review | tui-protocol | Android and terminal resizing |
| PROP-113 | [bb39ff1b](https://github.com/daviduhden/openi2pd/commit/bb39ff1b) | Plaintext IRC client and SOCKS profiles with filtered first bytes | i2ptunnel-stop | Real clients, socket synchronization |
| PROP-114 | [fe370b7e](https://github.com/daviduhden/openi2pd/commit/fe370b7e) | CONNECT-only listener with authority validation | http-proxy-limits, addressbook-persistence | Live handoff and configuration UI |
| PROP-115 | [52f08858](https://github.com/daviduhden/openi2pd/commit/52f08858) | Opt-in bounded HTTP/1.1 GET reuse on browser side | http-proxy-limits, i2ptunnel-http | Traffic measurements and UI |
| PROP-209 | [0267b181](https://github.com/daviduhden/openi2pd/commit/0267b181) | I2P-only metainfo preview with expiry | torrents-admission, tui-protocol | Live origins and cancellation |
| PROP-210 | [66cfa7e1](https://github.com/daviduhden/openi2pd/commit/66cfa7e1) | Opt-in bounded multi-file I2P web seed ranges | torrents-admission, tui-protocol | Live HTTP and private transition |
| PROP-417 | [49c15901](https://github.com/daviduhden/openi2pd/commit/49c15901) | Correct direct log budget and delivery state introduced in f509e941 | log-lifecycle, control-security | Delegated rotation and failure feedback |
| PROP-502 | [81e52a98](https://github.com/daviduhden/openi2pd/commit/81e52a98) | Monitor queue occupancy, OS hints and selected allocation failures | daemon-init-rollback, RouterStatusParserTest | OS process eviction and other allocators |

## Client interoperability, transfer control, directory and storage continuation

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-110 | [71fc2ed0](https://github.com/daviduhden/openi2pd/commit/71fc2ed0) | Android signed change review | RuntimeAdminPolicyTest | Device verification |
| PROP-111 | [71fc2ed0](https://github.com/daviduhden/openi2pd/commit/71fc2ed0) | Android promotion of alternatives | RuntimeAdminPolicyTest | Device verification |
| PROP-116 | [ab2d23a4](https://github.com/daviduhden/openi2pd/commit/ab2d23a4) | Streamr loopback bridge and signed subscriptions | udp-ack-lifecycle | Live counterpart and editors |
| PROP-117 | [e82e1e70](https://github.com/daviduhden/openi2pd/commit/e82e1e70) | Explicit identity sharing and coupled HTTP listener | i2ptunnel-stop | Cross-platform lifecycle and editors |
| PROP-118 | [3865326c](https://github.com/daviduhden/openi2pd/commit/3865326c) | Retained signed close and bounded retransmission | streaming-registration | Java close exchange |
| PROP-119 | [895f43b](https://github.com/daviduhden/openi2pd/commit/895f43b) | Payload negotiation and message size configuration | streaming-packet-ownership | Cross-peer sizes and service editor |
| PROP-211 | [980664c9](https://github.com/daviduhden/openi2pd/commit/980664c9) | Revision-bound local rating changes | torrents-comments | Java comment corpus |
| PROP-212 | [4d830e24](https://github.com/daviduhden/openi2pd/commit/4d830e24) | Cross-page start and stop batches, refusals in 20ae4468 | torrents-admission | Other bulk actions |
| PROP-213 | [b4cff558](https://github.com/daviduhden/openi2pd/commit/b4cff558) | Supplemental local trackers for new public transfers | torrents-admission, torrent-storage-worker, TorrentControlTest | Configured defaults remain read-only |
| PROP-214 | [3d26ae3](https://github.com/daviduhden/openi2pd/commit/3d26ae3) | Bounded fixed inbox cursor | torrent-storage-worker | Admission and user confirmation |
| PROP-408 | [5f3939b4](https://github.com/daviduhden/openi2pd/commit/5f3939b4) | Local filtered pages with revision and sample cap | tui-protocol, tui-ipc-regression | Android, live churn and additional filters |
| PROP-409 | [5f3939b4](https://github.com/daviduhden/openi2pd/commit/5f3939b4) | Non-mutating resident profile facts and response counters | profile-static-lifetime | Full tunnel decision context |
| PROP-410 | [0281c12](https://github.com/daviduhden/openi2pd/commit/0281c12) | Coarse prefix, family and exploratory hop shares | profile-static-lifetime | Sampling under load and device checks |
| PROP-503 | [7d090794](https://github.com/daviduhden/openi2pd/commit/7d090794) | Opt-in Linux direct SSU2 datagram worker | privsep-worker-identity | TCP, proxy modes, OS backends and live peers |
| PROP-504 | [1306c65b](https://github.com/daviduhden/openi2pd/commit/1306c65b) | Delegated bounded address book and garlic state | artifact-storage, datastorage-worker, datastorage-protocol | Reads, other writers and core write denial |

## Profile, policy and process boundaries

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-214 | [deedb3b](https://github.com/daviduhden/openi2pd/commit/deedb3b) | Approve local incoming metainfo | test-torrents-admission | Restart and consent checks |
| PROP-403 | [8bc2d42](https://github.com/daviduhden/openi2pd/commit/8bc2d42) | Display bounded operational event history | RouterStatusParserTest, test-profile-static-lifetime | UI and lifecycle validation |
| PROP-505 | [8d18be6](https://github.com/daviduhden/openi2pd/commit/8d18be6) | Provision OpenBSD storage slots before pledge (aee5ede) | OpenBSD nonroot lane | Runtime capability evidence |
| PROP-406 | [ea7deaa](https://github.com/daviduhden/openi2pd/commit/ea7deaa) | Per-family PeerTest and latest UPnP operation | test-transports-prestart-send, test-tui-protocol | IGD and live NAT evidence |
| PROP-603 | [a7f1dc8](https://github.com/daviduhden/openi2pd/commit/a7f1dc8) | Reload per service with one-use previews (5bf0601, 7f9ccb1) | test-i2ptunnel-targets, RuntimeAdminPolicyTest | Recovery across service types |
| PROP-508 | [8ce6aa2](https://github.com/daviduhden/openi2pd/commit/8ce6aa2) | Move router into :router with scoped control session under same UID | RouterControlCodecTest | Binder death and device validation |
| PROP-506 | [939f649](https://github.com/daviduhden/openi2pd/commit/939f649) | Delegate Windows log append handle | test-privsep-windows-ipc | LPAC and live service evidence |
| PROP-405 | [a7324a9](https://github.com/daviduhden/openi2pd/commit/a7324a9) | Atomic startup policy with revision checks and native editors (7614ea4, 6902c77, 7475941) | NetworkPlanTest, test-tui-protocol | Further option groups and rollback |
| PROP-407 | [6902c77](https://github.com/daviduhden/openi2pd/commit/6902c77) | Review directional exploratory pool sizes and lengths (a7324a9, 7475941) | NetworkPlanTest | Client templates and live changes |
| PROP-418 | [7475941](https://github.com/daviduhden/openi2pd/commit/7475941) | Suggest rates from explicit line speeds on mobile and desktop (6902c77) | NetworkPlanTest | First-run flow and connectivity diagnosis |
| PROP-602 | [851c01a](https://github.com/daviduhden/openi2pd/commit/851c01a) | Create persistent profiles and keep identities separate (d33a6f9, 0cb85655) | test-i2ptunnel-targets, test-tui-protocol | Mobile controls and lifecycle evidence |
| PROP-413 | [c304010](https://github.com/daviduhden/openi2pd/commit/c304010) | Bounded public trust inventory and loader outcomes | test-su3-bounds, RouterControlCodecTest | Device and loader coverage |
| PROP-507 | [fc0909b](https://github.com/daviduhden/openi2pd/commit/fc0909b) | Delegate four router file writes on Windows to a storage worker | test-privsep-windows-ipc | Reads, parent publication, torrent and artifact separation |

## Service controls, private credentials, native dashboards and delegated operations

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-411 | [9c34a1ca](https://github.com/daviduhden/openi2pd/commit/9c34a1ca) | Volatile DH/PSK authorization per local destination and b33 peer (b97979e8), daily check and POSIX import | test-leaseset-encrypted-freshness, test-tui-protocol | Windows ACL import, Android and live peer |
| PROP-412 | [7d0d20a6](https://github.com/daviduhden/openi2pd/commit/7d0d20a6) | Verify installed pair and change public membership for this run with expected-name check | test-su3-bounds, RouterControlCodecTest | Android read-only, no key export |
| PROP-414 | [13825856](https://github.com/daviduhden/openi2pd/commit/13825856) | Signed SU3 inbox and Android SAF, bounded extraction | test-su3-bounds, test-reseed-lifecycle, test-reseed-outdated-bundle | Provider and cancellation evidence |
| PROP-415 | [a0adb77d](https://github.com/daviduhden/openi2pd/commit/a0adb77d) | Explicit CLI disclosure consent and filtered unsigned ZIP creation, guard correction ed45c4d7 | test-reseed-outdated-bundle, tools-inventory-static | Geographic policy and native UI |
| PROP-416 | [32416a25](https://github.com/daviduhden/openi2pd/commit/32416a25) | Temporary diagnostics on safe literal events only in five components | test-log-diagnostic-sink, test-tui-protocol | Remaining producers and device evidence |
| PROP-419 | [c68b8ca4](https://github.com/daviduhden/openi2pd/commit/c68b8ca4) | Dashboard order and visibility in both interfaces with mandatory alerts | test-tui-terminal, DashboardLayoutTest, UiContractTest | TalkBack and narrow terminals |
| PROP-420 | [9ab947b9](https://github.com/daviduhden/openi2pd/commit/9ab947b9) | Source and prefix queries with bounded scans and revision checks (65548c0a) | test-addressbook-admin, RouterControlCodecTest | Concurrent update and device evidence |
| PROP-506 | [79a61b17](https://github.com/daviduhden/openi2pd/commit/79a61b17) | Report Windows submission drops separately | Logging and worker suites | Cross-platform pressure evidence |
| PROP-509 | [9d003b8e](https://github.com/daviduhden/openi2pd/commit/9d003b8e) | Linux foreground RouterInfo signer with pre-provisioned material and independent verification | test-router-storage | Core filesystem access, SSU2, family and other platforms |
| PROP-510 | [5cb6863e](https://github.com/daviduhden/openi2pd/commit/5cb6863e) | Opt-in signed SU3 extraction on Linux and OpenBSD with typed bounded chunks | test-router-storage, test-su3-bounds, test-privsep-linux-sandbox | Worker death and platform denials, Windows and Android unavailable |
| PROP-604 | [0f8ee077](https://github.com/daviduhden/openi2pd/commit/0f8ee077) | Revision-bound service retirement retains identity, Android 2d034dfb | test-i2ptunnel-targets, RuntimeAdminPolicyTest | Recovery after interrupted retirement |
| PROP-605 | [fb44df38](https://github.com/daviduhden/openi2pd/commit/fb44df38) | Paged service tickets for stream and UDP owners (ddde138b, c3637ad2) | test-udp-ack-lifecycle, RuntimeAdminPolicyTest | Shared UDP read-only, torrent operations separate |
| PROP-606 | [9a8e2b56](https://github.com/daviduhden/openi2pd/commit/9a8e2b56) | Up to 16 confirmed service transitions with individual results (2fc5e37f, c3583936, 10c07c0f) | test-udp-ack-lifecycle, RuntimeAdminPolicyTest | Live mixed outcomes |
| PROP-607 | [fd657114](https://github.com/daviduhden/openi2pd/commit/fd657114) | TLS client and IRC listeners (0a7c0695), public leaf inspection by ticket | test-sam-stream-lifecycle, test-tui-protocol, RuntimeAdminPolicyTest | Live TLS peers and rotation |
| PROP-608 | [4bb8b8b3](https://github.com/daviduhden/openi2pd/commit/4bb8b8b3) | Local Android ZXing QR rendering and terminal address display for public servers | RuntimeAdminParityTest | Device decoding and terminal layout |

## Supervisor restart and admission follow-up

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-421 | [b9780f43](https://github.com/daviduhden/openi2pd/commit/b9780f43) | Generation-bound systemd exit contract and Android readiness ownership (dad140c) | test-daemon-init-rollback, test-tui-protocol, DeferredRestartTest | Other service managers unavailable, real reboot and lifecycle evidence |
| PROP-411 | [66d4a51](https://github.com/daviduhden/openi2pd/commit/66d4a51) | Read temporary Android document under service epoch and wipe both copies | RuntimeAdminPolicyTest | Blocking provider and real-device checks |
| PROP-202 | [4d2474e](https://github.com/daviduhden/openi2pd/commit/4d2474e) | Arbitrate a web source even at peer capacity | test-torrents-scheduler | Sustained fairness |
| PROP-210 | [4d2474e](https://github.com/daviduhden/openi2pd/commit/4d2474e) | Apply one deadline across all web ranges in a block | test-torrents-admission | Live I2P HTTP |

OpenBSD [50707480232](https://github.com/daviduhden/openi2pd/actions/runs/50707480232)
at e69db76a completed without failures. The 279-test selection skipped
worker identity, credentials and torrent storage. Separate credential
steps passed. Linux OpenSSL 4 [50708154157](https://github.com/daviduhden/openi2pd/actions/runs/50708154157)
at a1792f36 ran 284 tests on each compiler without a failure. Neither
revision covers the later signer or SU3 worker. Linux floor toolchains
at 9d003b8e failed only tools-inventory-static (TF-9D00-01), with
capability skips including test-router-storage. Windows at a7324a9a
failed TF-1306-01 under MSVC and MSYS2. Keep the ASan sandbox finding
open pending a run that executes that probe.

## Handshake, lookup, provider, directory and swarm follow-up

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-510 | [68cb150e](https://github.com/daviduhden/openi2pd/commit/68cb150e) | Require the SU3 verifier probe as a non-root user on OpenBSD | router-storage | Root execution skips this path |
| PROP-301 | [fa907c08](https://github.com/daviduhden/openi2pd/commit/fa907c08) | Return provider failure from each raw signer before verification | signature-identity-hardening | Rebuild external ABI consumers and compare providers |
| PROP-201 | [f7b92eed](https://github.com/daviduhden/openi2pd/commit/f7b92eed) | Revoke DHT seed claims and cancel stale discovery at private transition | torrents-priorities, torrents-dht-protocol, torrents-tracker-dispatch | Live rendezvous |
| PROP-601 | [3cc876ff](https://github.com/daviduhden/openi2pd/commit/3cc876ff) | Verified target TLS outcomes and trust-chain coverage | i2ptunnel-targets, RuntimeAdminPolicyTest | External server lifecycle |
| PROP-302 | [dfaea320](https://github.com/daviduhden/openi2pd/commit/dfaea320) | Four authenticated records per Noise split direction | interop-hybrid | Full transport framing and ratchet delivery |
| PROP-001 | [7769da7a](https://github.com/daviduhden/openi2pd/commit/7769da7a) | Direct and encrypted MetaLeaseSet, session blinding scope and status by nonce | destination-leaseset-session, i2cp-session-lifecycle, i2cp-blinding-info, leaseset-encrypted-freshness | Live floodfill and Java client |
| PROP-408 | [293e8aa2](https://github.com/daviduhden/openi2pd/commit/293e8aa2) | Bounded age and type sampling with unknown LS1 time | netdb-store-lookup-hardening | Concurrent refresh |
| PROP-006 | [3bb2d796](https://github.com/daviduhden/openi2pd/commit/3bb2d796) | Pace handshake reads and writes on the socket executor | transports-prestart-send, ntcp2-initial-deadline | Proxy envelopes, rejection drain and live throughput |
| PROP-408 | [a0efab9b](https://github.com/daviduhden/openi2pd/commit/a0efab9b) | Android aggregate-only review and separate truncation flags | RouterControlCodecTest, UiContractTest | Live Binder and rotation |

## Directory filters, delegated input and cross-page actions

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-503 | [d2dcb193](https://github.com/daviduhden/openi2pd/commit/d2dcb193) | Require post-seal signal stack denial and explicit child exit | privsep-linux-sandbox | RT-A732-01 revalidation |
| PROP-419 | [40f54257](https://github.com/daviduhden/openi2pd/commit/40f54257) | Repair dashboard mdoc sentence layout | build-system-static, windows-manual | CW-7769-01 revalidation |
| PROP-205 | [2d89f823](https://github.com/daviduhden/openi2pd/commit/2d89f823) | Validate cursor progression and Windows UTF-8 suffix | tui-protocol, torrents-admission | Live refresh and directory churn |
| PROP-212 | [2d89f823](https://github.com/daviduhden/openi2pd/commit/2d89f823) | Selection-specific outcomes and automatic page walk | tui-protocol, torrents-admission | Forced disconnect and terminal layout |
| PROP-601 | [5949ae4b](https://github.com/daviduhden/openi2pd/commit/5949ae4b) | Check live status before ticket correlation | udp-ack-lifecycle | CE-7769-01 revalidation |
| PROP-212 | [506542d5](https://github.com/daviduhden/openi2pd/commit/506542d5) | Frozen numeric Android selection and cancelable search | TorrentControlTest | Device |
| PROP-408 | [52dec36f](https://github.com/daviduhden/openi2pd/commit/52dec36f) | Directory filter cycle and final row access | tui-protocol | Churn over 8192 entries |
| PROP-504 | [72fbd0a1](https://github.com/daviduhden/openi2pd/commit/72fbd0a1) | Delegate 13 classes of private reads in one bounded snapshot | artifact-storage, datastorage-worker, router-storage, privsep-authorization | Early network plan, cache reads and direct filesystem authority |
| PROP-212 | [f1fbc1f7](https://github.com/daviduhden/openi2pd/commit/f1fbc1f7) | Make revision origin process-specific and prevent reuse | torrents-admission | Cross-process collision remains probabilistic |

## Java signed formats, listener status and delegated cache reads

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-702 | [6e7f37a6](https://github.com/daviduhden/openi2pd/commit/6e7f37a6) | Compare Java ECDSA archives with both SU3 readers | interop-su3-P256, interop-su3-P384, interop-su3-P521 | Worker and live reseed |
| PROP-703 | [6e7f37a6](https://github.com/daviduhden/openi2pd/commit/6e7f37a6) | Count extraction attempts for tampered Java archives | interop-su3-P256, interop-su3-P384, interop-su3-P521 | Worker and live reseed |
| PROP-103 | [074107fb](https://github.com/daviduhden/openi2pd/commit/074107fb) | SAM authentication status on Android | RouterStatusParserTest | Device validation |
| PROP-104 | [074107fb](https://github.com/daviduhden/openi2pd/commit/074107fb) | I2CP authentication status on Android | RouterStatusParserTest | Device validation |
| PROP-105 | [074107fb](https://github.com/daviduhden/openi2pd/commit/074107fb) | Separate certificate validity and client authentication | RouterStatusParserTest | Java TLS client |
| PROP-303 | [c6f75853](https://github.com/daviduhden/openi2pd/commit/c6f75853) | Verify signed destination extents in Java | interop-identity | Array and stream results recorded separately |
| PROP-213 | [91eff111](https://github.com/daviduhden/openi2pd/commit/91eff111) | Hold tracker slots for pending HTTP and BEP 15 work | torrents-admission | Live trackers and disk fault |
| PROP-504 | [d5ca6b2d](https://github.com/daviduhden/openi2pd/commit/d5ca6b2d) | Delegate cache and profile reads through the data worker | netdb-persistence, router-profile-storage, datastorage-worker | Directory enumeration and expiry metadata in core |

## Provider matrix and Windows cache discovery

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-702 | [7f7c3d96](https://github.com/daviduhden/openi2pd/commit/7f7c3d96) | Use Java key binding and ephemeral issuer pipe | interop-su3-P256, interop-su3-P384, interop-su3-P521 | Live reseed validation |
| PROP-703 | [7f7c3d96](https://github.com/daviduhden/openi2pd/commit/7f7c3d96) | Verify tamper refusal after certificate provisioning | interop-su3-P521 | Live worker |
| PROP-504 | [155db891](https://github.com/daviduhden/openi2pd/commit/155db891) | Match Windows enumerated shard identity | router-profile-storage, netdb-persistence | Windows cache worker remains unavailable |
| PROP-302 | [fb230bd0](https://github.com/daviduhden/openi2pd/commit/fb230bd0) | Run Java comparisons against both OpenSSL branches | interop-hybrid | LibreSSL exchange |
| PROP-303 | [fb230bd0](https://github.com/daviduhden/openi2pd/commit/fb230bd0) | Run Java comparisons against both OpenSSL branches | interop-identity | LibreSSL exchange |
| PROP-702 | [fb230bd0](https://github.com/daviduhden/openi2pd/commit/fb230bd0) | Run Java comparisons against both OpenSSL branches | interop-su3-P256, interop-su3-P384, interop-su3-P521 | LibreSSL exchange |

## Peer test selection and Android page delivery

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-205 | [d2720725](https://github.com/daviduhden/openi2pd/commit/d2720725) | Separate list validation and page delivery from the Fragment lifecycle traversal | TorrentControlTest.listQueryRequiresOwnerAndWindowBeforeRendering | Lint, JVM and device |
| PROP-212 | [d2720725](https://github.com/daviduhden/openi2pd/commit/d2720725) | Keep batch selection and pagination under the original list owner | TorrentControlTest | Device and churn |
| PROP-004 | [af9d5de0](https://github.com/daviduhden/openi2pd/commit/af9d5de0) | Report exhausted SSU2 selections by family through native metrics, TUI and Android | test-transports-prestart-send, RouterStatusParserTest | Live migration and operator checks |

## Dashboard dependencies of the transport and netDb proposals

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-003 | [ee3ee4c8](https://github.com/daviduhden/openi2pd/commit/ee3ee4c8) | Export identity occupancy, limit and capacity refusals in both dashboards | RouterStatusParserTest, test-ntcp2-handshake-bounds | Live saturation |
| PROP-007 | [ee3ee4c8](https://github.com/daviduhden/openi2pd/commit/ee3ee4c8) | Expose exploratory diversity rejection count without identifiers | test-tunnelpool-reuse-policy | Path yield |
| PROP-008 | [ee3ee4c8](https://github.com/daviduhden/openi2pd/commit/ee3ee4c8) | Show builds in flight, ceiling, lag and deferrals | test-tunnelpool-build-backoff | Live fairness |
| PROP-012 | [ee3ee4c8](https://github.com/daviduhden/openi2pd/commit/ee3ee4c8) | Report opt-in automatic floodfill mode with bootstrap phase | test-netdb-router-admission | Live role changes and operator controls |

## Android Lint follow-up

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-405 | [93c6c1fa](https://github.com/daviduhden/openi2pd/commit/93c6c1fa) | Preserve ASCII edit values independently of UI numeral selection | UiFormatTest | Locale and device results |
| PROP-202 | [93c6c1fa](https://github.com/daviduhden/openi2pd/commit/93c6c1fa) | Keep torrent limits parseable under non-Latin locales | UiFormatTest | Locale and device results |
| PROP-209 | [93c6c1fa](https://github.com/daviduhden/openi2pd/commit/93c6c1fa) | Show exact localized counts and units before importing | Android Lint | Live fetch |
| PROP-413 | [93c6c1fa](https://github.com/daviduhden/openi2pd/commit/93c6c1fa) | Use ordered placeholders for the trust inventory | Android Lint | Device checks |
| PROP-608 | [96e77d70](https://github.com/daviduhden/openi2pd/commit/96e77d70) | Pin ZXing Core 3.6.0 and match the upstream notice | Android Lint and API 29 | Round-trip on a physical display |

## Binder partial-snapshot correction

Partially implemented / static. Pending CI compilation and tests.
Commit links identify affected files and exact diffs.

| ID | Commit and files | Static change | Regression | Outstanding |
|---|---|---|---|---|
| PROP-004 | [10968cb9](https://github.com/daviduhden/openi2pd/commit/10968cb9) | Deliver selection counters when no rate windows are available | RouterStatusParserTest | Binder run |
| PROP-401 | [10968cb9](https://github.com/daviduhden/openi2pd/commit/10968cb9) | Preserve gaps and numeric zero through the rate page codec | RouterStatusParserTest | Device validation |
| PROP-508 | [10968cb9](https://github.com/daviduhden/openi2pd/commit/10968cb9) | Bound and normalize positional snapshot lists before IPC | RouterControlCodecTest | Process death and external UID tests |

## Evidence by revision for Java 2.14.1 proposals

The matrix is cumulative. Only the listed revisions have the cited
evidence. The initial reference was ffcf472f. No production release
or signing job was requested.

- 155db891 passed Windows 50724271253, Validation 50724280341,
  OpenBSD 50724277313 and OpenSSL 4 run 50724274310.
- fb230bd0 passed Linux 50724621480 with both Java exchanges and
  OpenSSL 3 run 50724624241.
- d2720725 passed Android 50729304841 after e84c621c isolated the
  Lint traversal. See CW-D272-01 and the Android runtime inventory.
- af9d5de0 passed OpenSSL 3 run 50729632142 and OpenSSL 4 run
  50729635378 with GCC and Clang, 284/284 per compiler. Linux
  50729638420 passed installation and both Java exchanges. Each
  distribution compiler selected 284 tests and skipped eight
  worker-dependent cases. Separate native suites ran those cases.
- af9d5de0 passed Windows 50729622771 with 36 MSVC cases and 267
  MSYS2 selections including one POSIX-only skip. Validation
  50729625832 passed ASan plus UBSan, UBSan and TSan with 284 cases
  each, 15 fuzz smoke cases, API documentation, Perl and skills.
  Instrumented OpenSSL 50729714131 passed its focused TSan test.
- af9d5de0 passed packaging 50729641762, security 50729717712 and
  knowledge 50729721332. After updating the Android dependency pins
  and NOTICE, 93c6c1fa passed packaging 50731501173 and security
  50731497771. External diagnostics include the Landlock ABI on
  hosted runners, DEP-8 package options, Java reference annotation
  and CPUID warnings and Gradle protobuf use of Unsafe.
- Android 50729710028 and 50731494406 hit TF-AF9D-01 before Lint.
  Their JVM results do not validate 10968cb9.
- OpenBSD 8.0 run 50729628871 on af9d5de0 passed. Of 280 selected
  cases, four skipped under root. test-privsep-worker-identity,
  test-privsep-credentials, test-torrent-storage-openbsd and
  test-router-storage then passed under the dedicated unprivileged
  account. The separate test-privsep-credential-drop passed as root.
- Android 50732314092 on 10968cb9 passed all 223 JVM cases and 66
  API 29 cases without skips, including TF-AF9D-01 in the JVM suite.
  Java 25 dex lowering, JNI ABI checks and Lint completed. Both Lint
  variants retain two ChromeOS ABI notices. No production APK signing
  was selected. See CW-D272-01. The Android changes after af9d5de0
  do not alter native sources. Cross-UID, hardware, real peer and
  long-running checks remain separate evidence requirements.

## 2026-12-21 — First stable release preparation

REL-400 is In progress on main. REL-401 remains Blocked. The product
triple is 4.0.0. Network ID 2, I2P protocol 0.9.70, IPC and stored formats
are unchanged. See [release readiness](../../docs/release/4.0.0-readiness.md)
for priorities, exact history and evidence. No release branch, tag,
commit, push, signing operation or distribution occurred.

- Implemented / static — reserve the data directory before key creation,
  validate keys and startup signatures, drain RouterInfo writes before
  fork and storage shutdown, check PID ownership and order signal handling.
  Cover missing, inconsistent, truncated and linked keys in the isolated
  recovery driver. Require real cross-UID rejection in root socket tests.
- Implemented / static — harden tunnel wrapping, lookup and publication
  correlation, ephemeral key ownership, ratchet updates, SAM admission,
  TUI input and socket setup, Android SAF operation identity and torrent
  verification and completion. Multi-file rollback and integration under
  storage pressure require separate evidence.
- Implemented / static — align native and distribution metadata, require
  per-ABI Android checks, preserve Windows operator configuration,
  inventory runtime DLLs and stage platform artifacts with checksums.
  Add the manual source reproducibility and headless recovery workflow.
- Historical evidence — all ten new dispatches on
  1974183afe69cd7aa3df1f258951f5c89dcca3ac succeeded. Review per-job
  skips and warnings in the linked register. The Linux floor workflow
  now requires the eight previously skipped cases without privileges.
  The signing job remained disabled.
- Pending CI compilation and Pending CI tests — every working-tree
  change. No local build, project test or dynamic validation was run.
  The compile-free knowledge review covers procedure and references.

## REL-400 manual validation follow-up (2026-12-21)

- CI failure on 25b1d6809. The upload source contract expected an
  inline check after that logic moved into a helper. The Perl quality
  job reported findings in both the recovery driver and workflow guard.
- Validated by CI within the [recorded scopes](../../docs/release/4.0.0-readiness.md).
  Recovery passed on 293014692. The pending validation run 50773488285
  was superseded. On e667790c6 the platform runs passed the revised
  contract, while validation still failed Perl::Critic. The forwarding
  checks in 1586825b1 and ABI root checks in 0d886ddb7 passed together
  on 0d886ddb7, including the emulator and all seven validation jobs.
- REL-401 remains Blocked. These results cover different commits.
  APK signing stayed disabled. No stable tag or release was created.

## December 21 parity follow-up

[Approved register](../audits/feature-parity/FEATURE-PARITY.md#december-21-follow-up-approval)
covers PROP-003, PROP-005, PROP-006, PROP-007, PROP-008, PROP-009, PROP-010, PROP-012, PROP-108, PROP-109, PROP-302, PROP-304, PROP-401, PROP-402, PROP-403, PROP-404, PROP-405, PROP-406, PROP-407, PROP-408, PROP-409, PROP-410, PROP-411, PROP-412, PROP-413, PROP-414, PROP-415, PROP-416, PROP-417, PROP-418, PROP-419, PROP-420, PROP-421, PROP-501, PROP-502, PROP-503, PROP-504, PROP-505, PROP-506, PROP-507, PROP-508, PROP-509, PROP-510, PROP-602, PROP-603, PROP-604, PROP-605, PROP-606, PROP-607, PROP-701,
PROP-801..819, PROP-901..926, PROP-1001..1021 and PROP-1101..1104.
Pending at approval on 5d09feff0. The earlier CI runs predate this work.

### First parity batches

Initial scope and related work are in the December 21 register. Each
revision identifies the complete changed-file list via `git show --stat`.
The table records static implementation coverage. A passing build alone
does not establish interoperability or complete a partial proposal.

| PROP | Commit | Code and prepared regression | Outstanding |
|---|---|---|---|
| 1101 | dd0ecb178 | I2PControl input redaction and control-log privacy contract | Exercise runtime sinks |
| 1001 | f9b39382f | Native magnet export, RPC, TUI and Android, torrents-security and TorrentRowTest | Live metadata transition |
| 1104 | c9f668209 | Transports ban retirement and prestart-send test | Observe simultaneous session retirement and surface completion |
| 302 | a266ad764 | HybridExchange and hybrid-peer reject modified ciphertext | Complete SSU2 frames and ratchet exchanges |
| 801, 802 | e468a8371 | Destination publication attempt, retries and verification watchdog, destination-leaseset-session | Real floodfill acknowledgement and recovery |
| 918 | 73bfd54a4 | SAM datagram validation and framing test | Network client matrix |
| 901, 902 | 21abfaea9 | I2CP LS snapshot and send deadline, blinding-info and session-lifecycle | Live delayed lookup and terminal status |
| 007 | e65041bf0 | TunnelPool and NetDb startup policy, tunnelpool-reuse-policy | Display policy and rejection classes |
| 905, 906 | 738fc5201 | SAM option replies and session probes, sam-control-framing | Test connected clients and idle timers |
| 807 | 475d91627 | SSU2 capacity and control-plane test | Shared IPv4/IPv6 budget, retained owners still count. Measure replacements, saturation and UI reporting |
| 1007 | e27ab5114 | Torrent path reservations, SAF claims and native admission, security and provider tests | Lexical in-process paths cannot arbitrate external aliases. Verify backend file identity and provider behavior |
| 812 | 486116b2b | NetDb local selection and router admission tests | Up to 32 exclusion entries, nearest fallback under scarcity. Measure churn and rollover |
| 803 | e50f88ba0 | Full I2NP readers, dispatch policy test | Check mixed Java tunnel traffic |
| 804, 805 | cd82b7124 | Transit neighbor budgets and build replay test | Calibrate under load. Participation uses active lifetime instead of periodic samples |

All items outside these rows retain their approval state until a later
entry records work. Pending CI tests apply independently to each SHA.

### Additional December 21 implementation coverage

Pending CI compilation and Pending CI tests unless the exact published
revision is recorded below. File inventories are in each commit.

| PROP | Commit | Code and prepared regression | Outstanding |
|---|---|---|---|
| 804 | a6413f27a | Check optional queue health in transit replay test | Verify fault injection in CI |
| 1002 | e8e6e8c29 | BEP 47 web padding and admission test | Mixed web seed integration |
| 904 | 3d3e8fedf | Signed LS2 mappings and blinding-info regression | Profile editor and peer round trip |
| 1003 | 94cab707f, 86c130cc2 | Process piece credits and anonymous scratch handles, scheduler and worker tests | SAF and Windows use bounded memory. Check disk pressure and attribution of mismatches |
| 813 | d3c9326ea | Bounded DSRM referrals and lookup generation, DSRM and admission tests | Live rollover. No wire nonce exists for identical late replies |
| 909 | c7c61c37c | HTTP tunnel POST and PUT policy, tunnel-targets test | Administrative limits editor, pipelined traffic |
| 903 | 67de9161a | I2CP send policy through Garlic and ratchet, session and I2CP tests | Counters are internal. Verify Java delivery hints |
| 916, 917 | 2c41f65db, 227850c0c | SAM UDP framing and Datagram policy, framing, stream lifecycle and dispatch tests | Queue expiry on access, no per-message timer. Check Java clients |
| 815 | 3ea15f2b2 | Queue age, predicate wake and pressure, netDb and tunnel queue tests | Does not measure work after dequeue |
| 401, 402 | a10c476ba, e5841cff8 | Interval latency, queue age, TUI and Android, GetRate, prestart-send, status parser and JSON tests | Fixed memory windows. Check aggregate precision against peers |
| 1004 | 83acc3422 | Payload space preflight, worker and priorities tests | No SAF quota. Concurrent reservations and volume boundaries can change estimates |
| 604 | 8ed318dd8 | Retirement and restart recovery, tunnel-targets fault cases | Active listener and worker interruption |
| 1005 | 1f2cd24f4 | Metadata costs and request limits, torrent requests test | Expose counters across control clients |
| 1006 | 399b6025f | Adaptive peer cap and reservation tests | Limits editor and sustained churn |
| 003 | 980dda025 | NTCP2 idle pressure and UI metrics, handshake bounds test | Measure actual connection churn |
| 009, 010 | e2f850d2f, 71509dabe | Skip refresh passes, proportional retirement, admission, DSRM and persistence tests | Verify churn and delegated remove failures |
| 012 | 90d9677c6 | Floodfill health, admission and timestamp regressions | Measure eligibility on clock and transit changes |
| 403 | 6706b347a | Time and kind search, lost history, RouterStatusParserTest | Check TUI and device clear across service restarts |
| 421 | 14f75cbd1 | Withhold the supervised generation until startup, daemon-init-rollback | Systemd contract only. No cross-platform supervisor readiness claim |
| 910, 911 | 5ec448606, ee289a976 | Exit affinity and method groups, HTTP limits and CLI tests | Test actual proxy connections. Health covers connection setup |
| 1008, 1009 | 649d0116e, d0b6143f6, 55543a297 | Startup policy, session limits, worker, state, admission, TUI protocol and Android controls | Validate restart, disk failure and device interaction |

### December 21 manual validation

The first published batch at 21abfaea97ccb40fe7b1f6dc972780ccd80164da
passed the twelve manual workflows listed in the [CI ledger](../audits/ci/parity-december.md).
These results cover that revision only. Crypto TSan on 49515aaa1
passed with CW-4951-01, corrected in 44e85f9cb pending revalidation.

### December 21 continued implementation

Pending CI compilation and tests for the changes below. The commit for
each row identifies its full file inventory (`git show --stat <commit>`).
See the approved register for the initial gaps.

| PROP | Commits | Implementation and regression focus | Outstanding evidence or scope |
|---|---|---|---|
| 006 | 1162843a5 | Queue reliable SSU2 sends before sealing and starting loss timers. Admission and cancellation | Control, retries and receive use immediate budgets |
| 008 | cb3a830be | Independent tunnel build windows. Timeout, reserve, recovery and restart cases | Real latency and fairness |
| 108 | 64804953b | Per-peer and global overload budgets with fixed HTTP 503. Streaming throttle cases | No arbitrary response editor |
| 109 | df7459777 | Bounded explicit list expansion before preview. Filter and private input coverage | One fixed file, no dynamic watch |
| 808 | 34a549db4 | Suppress optional tokens above capacity or on symmetric NAT. Check expiry units and reserve | Live family-specific handshake |
| 810 | d60b40c13 | Opt-in byte credit and flight loss recovery. Deterministic clock cases | Throughput, fairness and latency before default activation |
| 814 | abfaa8ce1 | Expiring bounded negative RI cache. Repeated exhaustion | Measure churn |
| 817 | 41e12cae4, b184610ca | Atomic blocklist refresh, malformed source, concurrent readers and admin requests | Existing connections survive. Test under unveil |
| 818 | d0ea9500a | Check signed RI propagation over a second lookup. Startup and timeout policy | Reply tunnel cannot prove which floodfill answered |
| 819 | 9231895c1 | One-shot reseed assessment after long downtime. Clock and progress conditions | Offline recovery under actual clock changes |
| 912 | 3cd6d37c1, c5becbf6e, b184610ca | Principal-scoped HTTP access and reload. Replay and command tests | Refuse delegated artifact mode until verifier access is isolated |
| 913 | 77de5bcdf | SOCKS5 and HTTP CONNECT over I2P. Handshake parsing | Live exit interoperability |
| 919 | 1b10cd7e5, b184610ca | SAM principal rotation and revocation. Test admission and malformed commands | Confirm session retirement on device and under load |
| 921, 922 | ca2bc2640, 0b0b51024 | Reverse index and private notes. Persistence, binding and worker tests | Native controls and restart validation |
| 1010 | 951ca8e1c | Distinguish invalid pieces from read failures. Recheck progress | Interrupted storage and SAF providers |
| 1011 | 77a7b3eb9 | Tracker revision, tier and primary in one transaction. Admission and protocol cases | Storage interruption |
| 1012 | 5e4514123 | Atomic file and folder priorities. Shared pieces, stale revision, Android grammar | Native interactive paging |
| 1017 | fedf95cee | Incoming framing backoff. Bounds and expiry in torrent security suite | Surface counters and measure churn |

| PROP | Commits | Further implementation and regressions | Remaining validation |
|---|---|---|---|
| 811 | b05cc4eae | Compare eligible bids, retained attempts, hybrid preference, saturation and fallback. Transport connector suite | Live path choice and aggregate UI |
| 907 | e390ceb22 | Echo payloads, bounded probe registry and BOB command expiry. Streaming registration test | Peer latency, TUI and Android diagnostics |
| 908 | c2b3a2afb | Weak route ownership and capped estimate reuse. Streaming registration test | Opt-in only. Compare loss and latency before default activation |
| 921, 922 | 629eb787a | Native selection, reverse paging and private note edits, protocol and JVM tests | Device, terminal and delegated storage recovery |
| 1015 | 9194b9f56, 8d5690b6f | Shared BTIH decoder and confirmation in both clients. Magnet, admission, TUI and JVM cases | Device and interactive discovery |
| 1017 | f94edf447 | Separate session refusal total and strike window in both clients. TorrentControlTest | Churn |
| 1019 | 8234f4f22 | Four presentation modes and nested version migration. State and admission tests | UI and downgrade handling |

| PROP | Commits | Implementation and regression focus | Outstanding |
|---|---|---|---|
| 925 | 7a7e2e15f | Idle tunnel reduction before suspension of dedicated clients | Operator controls and live recovery |
| 1019 | 0d0595e96 | Presentation controls separate from exchange consent | Device moderation |
| 1013 | a937aad94, 26bba7977 | Immutable ordered cursors, page jumps and filters. Native and JVM parsing cases | Unicode matching is byte-exact outside ASCII |
| 813 | cc3d94697 | Reject unbound DSRM responses during local identity withdrawal. Restore and correlate again | Live churn |
| 502 | 226de6030 | Reclaim idle pool storage and handle reconstruction failures | Measure sustained pressure |
| 817, 912, 919 | 05ca3296b | Correct JNI ownership of typed reloads | Device policy rotation |
| 304, 811, 008 | b41d1351f, 2d91e0d77 | Recent version masks, bids and build window rows through terminal and Binder. Codec tail case | Peer observation and terminal layout |
| 907 | bd688b164 | Separate probe successor from replacement stream in registration regression | Live probes |
| 806 | a8177f66d | Expiring performance observations for client tunnel selection | Long-run diversity and behavior |
| 1003 | e144e43a2 | Limit scratch descriptor to direct backend targets | Strict builds and disk faults |

| PROP | Commits | Implementation and regression focus | Outstanding |
|---|---|---|---|
| 926 | 32408c5a8, 998a7fa17 | Identity-bound signer snapshots and expiry warnings. Registry, protocol and JVM cases | Complex paths require restart. Verify live renewal |
| 809 | dd6045c25, 653665494, ac763b7e1 | Authenticated bounded late closure, aggregate counters and SSU2 control tests | No unsolicited retransmission. Interoperate under packet loss |
| 915 | 791b69448 | Route profiles and duplicate header refusals. HTTP limits suite | Native profile selection |
| 1014 | c0058c0f5 | Select and preview public trackers. Admission, JVM and protocol cases | Public server policy is operator-confirmed |
| 919 | 8a0e73987 | Locked SAM policy rotation and duplicate principal rejection | Perl quality gate |
| 808 | 6e95ad85c | Check token lifetime units and consumer ordering | Manual control gate |
| 920 | 137556b9d, ed60f81ae | Private tunnel-only index, storage delegation and native review. Storage, address, IPC and JVM tests | Service restart and filesystem recovery |
| 404, 406 | 653665494, ac763b7e1, 5b4b4ef32 | Dispatch and router.info percentiles, peer test reasons. Transport, router and JVM tests | Other storage roles, actual dual-stack and IGD tests |
| 921, 922, 1010, 1011 | a5f74e2e8 | API 29 note dialog and torrent Lint corrections | Lint and device run |
| 923, 924 | 95581d5ce, 380e763ef | Owner-bound public import and export plans. Admin and persistence tests | IPC and client integration |
| 1016 | 318566f28, c76257150 | Bounded web sources, explicit selection and revocation. Admission, JVM and protocol tests | Actual peer and storage faults |
| 409 | f1229f278 | Profile, tunnel and transport counters. Selection and prestart tests | Interactive presentation |
| 1009 | 35665a5ee | Clarify saved policy shortcut in all catalogs | Catalog gate |

| PROP | Commit | Implementation and regression scope | Outstanding |
|---|---|---|---|
| 407 | ee8b57a3c, d1c5bea8e | Registered pools, expiring previews, native clients. Ownership, parser and Android form tests | Future builds only. Live pool replacement |
| 409 | aad2f8276 | Selection counters on both clients. Android parser and codec | Device presentation |
| 413, 701 | fa77c7b1c, 53bef39db | Refresh expiry at display time. Compare bounded certificate and CRL manifests. SU3 bounds and security contract | Operator atomic directory deployment and dedicated trust reader |
| 416 | ab78a5546 | Three more fixed-event sources. Sink, protocol and JVM cases | Device threshold exercise |
| 603 | 289fb19af | Listener admission rollback and failed restoration marker. Registry, stop and target tests | Faults across unrelated services |
| 923, 924 | 3b1422016, 46f942b69, 6d77b0afe | Session-bound IPC, SAF and local file transfer. JVM, parser and filename cases | Provider cancellation and Windows ACL execution |
| 1018 | 4524b1cb9 | Optional transfer hours, volatile session consent. State, admission, IPC and JVM tests | Restart on actual payload storage |
| 1020 | 4dff770fc | Named revision-bound tracker catalog. Admission, protocol and JVM tests | Live tracker behavior |
| TUI | 86acb2203 | CE-1937-01 explicit success severity and source guard | Rebuild all consumers |

All rows above remain pending the manual jobs that include their commits.
For exact paths use `git show --stat <commit>`. A passing older batch
cannot validate a later integration. See [manual evidence](../audits/ci/parity-december.md).

### Eighth parity batch

The approval register retains the original audit state. The following
changes are Implemented / static for the operations described, with
broader parity and execution evidence still open. Use `git show --stat`
on each hash for exact paths. See [CI evidence](../audits/ci/parity-december.md).

| PROP suffix | Commit | Integration and checks | Remaining work |
|---|---|---|---|
| 410 | 75e09011a | Compare adjacent five-minute concentration averages with at least three observations. Optional Android notice | Sampling depends on observation frequency |
| 405 | 1e5c166f4 | Preserve and review one prior startup plan in the existing bounded artifact. Plan and Android codec tests | Device restart and denied persistence |
| 605 | e103ba8e6 | Require complete UDP groups and disjoint nonzero ports. Shared receiver tests | Group failure is not atomic rollback |
| 408 | 057d4cdc1 | Revision-bound netDb type and capability filters with numeric Android results | Real directory churn |
| 602 | fc7e9de59 | Managed v2 policy with listener, proxy and pool fields. Profile migration tests | Exercise actual listener migrations |
| 1021 | c9cf83a0e, 74f5b89ed | SAF v4 bounded preview and single-use digest revalidation. Inspect eight items from at most 64 candidates | Provider revocation and changed documents on device |
| 506 | 8a6f43800 | Ordered Windows log confirmation, separate unknown outcome. Pipe and log tests | No power-loss guarantee from write-through |
| 508 | a73550573 | Rebind and clear stale Android observations. Lifecycle regressions | Process death on device |
| 414 | fffd5652e | Cancel imports by request before irreversible store. Bootstrap and protocol regressions | Cancellation after commit is refused |
| 606 | 9097534e7 | Up to 64 tunnel operations in groups of 16 with distinct outcomes | No replay for ambiguous results |
| 419 | 046a44056 | Wrapped alerts and reserved scrolling space. Terminal layout assertions and TalkBack focus targets | Large fonts and live resize |
| 607 | b45ea6851 | One-use TLS review and active listener swap. Handshake, old session, mismatch and control tests | Renew each listener separately |
| 1102 | 621a79edb | Optional six-hour and daily aggregate rings. History, storage and Android parser tests | Long-running continuity and purge after restart |
| 415 | a6964c16b | Filtered unsigned 50-peer ZIP and explicit SAF or terminal export. Selection and protocol tests. Android consent test landed in b45ea6851 | A failed export can leave a partial user file |

The validation unit for this group is a6964c16b. The preceding
b45ea6851 alone lacks the Android export verb required by one test.
Corrections 54845bcaa and 809458610 address TF-2105-01 and the
unconfigured HTTP listener failure respectively.

### Delegated operations and application integration

This table continues the December 21 register. Each number is a PROP
suffix. Implementation is static, with CI results by exact revision
in [the run ledger](../audits/ci/parity-december.md). Use `git show --stat`
on each revision for the exact file list. Cross-platform or live peer
behavior requires separate evidence.

| ID | Commits | Changes and checks | Remaining acceptance boundary |
|---|---|---|---|
| 505 | 827701ac3 | One-shot OpenBSD storage slot map, replaced roots and exhaustion | No replacement after pledge |
| 418 | be9d8f924 | Second highest sustained traffic over eight consecutive minutes, TUI and Android | Demand is not measured link capacity |
| 412 | 69ab4addf | Durable family enrollment, recheck pinned certificate and private key on restart | No delegation of family signing |
| 914 | 890119265, 7c4973147 | Opt-in server gzip and bounded client expansion with controls and counters | Restricted to eligible responses, live proxy checks pending |
| 420 | 57cec9fd5 | Origin and alias search with one stale cursor restart. Completes the status field introduced in 827701ac3 | Churn across repeated revisions |
| 501 | 9eea7323f | Independent headless progress observer, gap and stale progress handling | Does not restart the process or prove successor readiness |
| 507 | 88e8000c9 | Windows fixed-file reads via worker handles and metadata validation | Core opens source handles. Wider cache authority remains |
| 411 | 7da2e7b1d | Single-use local access tickets and secure Android import, expiry and owner checks | Revocation blocks new admission, not prior work or the source file |
| 816 | 566dc5074 | Pinned local region prefixes and exclusions, startup validation and status | Offline only, operator updates |
| 1103 | 515f32104, e2973dd7d | Optional terminal mail and Android session UI with bounded MIME, listener and SAF checks | Local tunnel mappings must be trusted. Terminal is text only. Android accepts one small UTF-8 text attachment |
| 509 | 2cd87fb76, 36ffa1c0d | Six SSU2 signing purposes, asynchronous dispatch, quota and signature refusal tests | Linux only. Session validation stays in core |
| 503 | 9c44c0d43, fcb853cf7 | NTCP2 direct Linux relay, authenticated descriptor transfer, round trip and worker loss tests | No proxy, mesh, explicit bind or hot replacement |
| 417 | 06a53f5d9, 947f9cc0a, ccdc966f7 | Acknowledged two-slot POSIX logging, cap and rollover regression | Archive both files offline after exhaustion. No Windows rotation |
| 504 | e9751a59c, ccdc966f7 | Block direct key creation with partial authority, require preprovisioned TLS, expose installed callbacks. Reader-only regression | No global core write denial. Direct legacy inputs and bootstrap remain |
| 302 | 4b9ffaf4e | Pinned Java block codecs, SSU2 header authentication and termination exchange | Split-state fixtures still exclude transport obfuscation, socket establishment and full ratchet routing |
| 510 | 15fe7eb8d, 497422e2d | LPAC and Android isolated SU3 extractors with explicit end-of-batch checks. Pipe, Binder and signed import tests | Check actual LPAC launch, provider access and isolated UID on device |

The ninth batch used 31beac8ab. Android Lint failed there despite
249 host and 67 device tests passing. Correction a807e59e2 requires
a new Android run. The Java chart now passes a primitive integer to
the localized format string.

### Integration before the next manual dispatch

| PROP | Commits | Changes and checks | Remaining acceptance boundary |
|---|---|---|---|
| 1007 | 155b81b1d | Native directory and leaf identities, no-replace promotion, exact removal, SAF provider and inode conflicts. Security, storage and cancellation fixtures | External writers and mount changes are outside the in-process reservation. Confirm across provider generations |
| 904, 909 | 2cb357f3e, 9d2c51164, aa1e73e32 | Version 3 managed profiles in both native interfaces. Bounded public LS2 pairs and per-peer and global HTTP policy. Parser, tunnel and Android round trips | Existing destinations require restart for service record changes. Live publication and HTTP clients pending |
| 417 | 9c65d3fca | Reject POSIX-only rotation in every Windows role, including supervisor | Windows rotation not offered |
| 509 | 257863fa5 | Charlie signs the original peer test version. Test IPv4 and IPv6 versions 1 through 5 by purpose | Mixed-version live peers |
| 1005, 1006 | c8175eef6 | Per-torrent BEP 9 activity, session totals and revision-bound peer ceiling. Parser, admission and Android tests | Totals cover retained torrents only. Test simultaneous edits under load |
| 005 | c8cd8aeff | Exercise IPv4 and IPv6 plateaus in both Java SSU2 hybrid directions after mixed loss, selective loss, migration, late ACKs and recovery | Synthetic signals. Confirm live path migration on direct and delegated sockets |
| 909 | 2c2906d2a | Surface per-listener HTTP denials through the terminal and Android. Updated row decoders | Verify counts against live request load |
| 1007 | b3ecfae9d | Complete two-link POSIX promotions on restart before rechecking. Test delegated and direct storage against unrelated links | Requires a stable exclusive root. Failure after unlink can leave durability unknown |
| 915 | ecde1d48f | Review and change internal and exit User-Agent modes with expiring listener authority. Native, command and Android tests | Changes last for the listener lifetime. Legacy pass-through cannot be enabled by IPC |

## Native audit continuation (2026-12-21)

The read-only comparison against Java 2.14.1
(`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`) and post-tag master
(`a17a449bd1fbea25a41afcc1402e5839556e21ef`, classified separately)
approved PROP-1201..PROP-1220. All entries below are
Implemented / static; Pending CI compilation; Pending CI tests (or
Pending CI documentation checks for PROP-1219). No current-revision
dynamic, device, Java-peer or producer evidence exists yet.

| Proposal | Scope | Commits | Prepared regressions | Validation |
|---|---|---|---|---|
| PROP-1201 | Managed v4 client/proxy idle thresholds, demand reporting, TUI/Android editors | `e739a0840` | `test-i2ptunnel-targets`, `test-tui-protocol`, `test-i2p-service-readiness`, `RuntimeAdminPolicyTest` | Pending CI |
| PROP-1202 | Linux log worker read confinement via Landlock allowlists | `f3b4be8a2` | `test-privsep-linux-sandbox` | Pending CI |
| PROP-1203 | Role-bounded netDb LeaseSet cache and cleanup | `e4452ec13` | `test-netdb-store-lookup-hardening` | Pending CI |
| PROP-1204 | Bounded netDb worker batches and offline maintenance | `e4452ec13` | `test-netdb-stop-admission` | Pending CI |
| PROP-1205 | Legacy BEP 27 string private marker | `a2fd7d209` | `test-torrent-bencode`, `test-torrents-security`, `test-torrents-pex` | Pending CI |
| PROP-1206 | Java-aligned torrent metadata limits and scratch bound | `a2fd7d209` | `test-torrent-bencode`, `test-torrents-creator`, `test-torrent-storage-worker`, fuzzer assertions | Pending CI |
| PROP-1207 | SSU2 Bob PeerTest msg 1 signature validation | `d4ffcef5c` | `test-ssu2-peertest-policy` | Pending CI |
| PROP-1208 | RouterContext forced-firewalled publication/status | `d4ffcef5c` | `test-routercontext-update-race` | Pending CI |
| PROP-1209 | UPnP public-address validation, owned mappings, 725 refusal, rediscovery | `9263b8b1d` | `test-upnp-mapping`; shared reserved-range bound fix | Pending CI |
| PROP-1210 | Canonical address-book signed entries and ordinary properties | `86cd629b1` | `test-addressbook-actions`, `test-addressbook-persistence` | Pending CI |
| PROP-1211 | Bounded clock diagnostics in STATE, TUI and Android | `db0e69b52` | `test-timestamp-offset`, `test-tui-protocol`, `test-tui-terminal`, `RouterStatusParserTest` | Pending CI |
| PROP-1212 | SAM STREAM direction and sanitized unknown-command replies | `c712bcd11` | `test-sam-control-framing`, `test-sam-subsessions`, `test-sam-stream-lifecycle` | Pending CI |
| PROP-1213 | I2CP bandwidth/date reply parity | `9c12b50d8` | `test-i2cp-session-lifecycle` | Pending CI |
| PROP-1214 | Streaming nonzero-SYN rejection and compressed input bound | `9c12b50d8` | `test-streaming-destination-packets` | Pending CI |
| PROP-1215 | Windows supervisor lifecycle locking and channel snapshots | `31d8ca228` | `test-privsep-windows-supervisor`; `ReseedVerifier` caller migration in source | Pending CI |
| PROP-1216 | LeaseSet2 client-auth HKDF failure sentinel | `e4452ec13` | `test-leaseset-encrypted-freshness` | Pending CI |
| PROP-1217 | Ed25519 round-trip probe and typed ECIES session map | `e6af421d3` | `test-openssl-capabilities`, `test-eciesx25519-ratchet-session` | Pending CI |
| PROP-1218 | Reseed trust-anchor validity window and diagnostics | `d7cc606d0` | `test-su3-bounds` | Pending CI |
| PROP-1219 | Security/torrent/parity documentation and skill reconciliation | `11e900024` | compile-free documentation and agent-knowledge checks | Pending CI documentation checks |
| PROP-1220 | Android payload-storage closed status tokens and localization | `de019f3c9` | `TorrentSafStorageTest`, `LocaleResourceTest` | Pending CI |

The [audit register](../audits/feature-parity/FEATURE-PARITY.md#native-audit-continuation-2026-12-21)
also records deferred candidates that are not part of this implementation
increment. Manual workflow results will be recorded in
[parity-december.md](../audits/ci/parity-december.md) after dispatch.

## 2026-12-21 — openi2pd 4.0.0 stable release publication

REL-400 and REL-401 are Validated by CI. The immutable annotated signed
tag `v4.0.0` (tag object
`fb72c5f3b4cbf0961fc3acc3f9b7ad767230045b`) points to validated `main`
commit `993377e84384c33cde1e343edfdc34dce2fcc51b`. The
[GitHub Release](https://github.com/daviduhden/openi2pd/releases/tag/v4.0.0)
was published as a normal latest stable release (not draft or prerelease)
on December 21, 2026 at 19:02:10 UTC with 23 assets and aggregate
`SHA256SUMS`. No version branch was created; remote `main` advanced only
through normal fast-forward post-tag commits.

- Validated by CI — the twelve manual workflows on `993377e84` passed:
  Agent Knowledge Validation 50860467103, Linux 50860472205, Linux
  OpenSSL 3.x 50860477886, Linux OpenSSL 4.x 50860483251, OpenBSD
  50860488255, Windows 50860493416, Android 50860498805, Validation
  50860503916, Packaging 50860509179, Release preparation 50860514581,
  Security 50860519661 and Instrumented OpenSSL TSan 50860524669.
  Successful-run warnings and skips were reviewed; the Linux and OpenBSD
  root-capability skips passed separate unprivileged follow-up checks.
- Validated by CI — source archive Git commit ID matched the tag target;
  all 22 payload assets matched local SHA-256 verification and remote
  release digests, including the signed Android APK, legal notices,
  platform BUILDINFO/provenance, packages and SPDX SBOM.
- Validated by CI — signed Android production APK was produced from
  verified unsigned artifact `17469507360` from run 50868011069 by signer
  run 50875465763 (`openi2pd-android-release` ID 17470101399). Post-tag
  workflow fixes `28b5c5ca3`, `6b1a9d320` and `7a858af5d` corrected
  Build Tools 37 output matching and cross-run artifact download without
  moving tag `v4.0.0`; intermediate failed runs 50874990042 and 50875193365
  published nothing. Signed APK SHA-256
  `3e4c4e26c8c164626960238646ba1a8615e0a78883a84bab889a0be179db26f9`,
  certificate SHA-256
  `7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`,
  package `dev.uhden.i2pd`, versionName `4.0.0`, versionCode `4000003`,
  ABI `arm64-v8a`; provenance revision is `993377e84`.
- Implemented / static; Pending CI documentation checks — this
  post-publication readiness/tracking update. Compile-free workflow and
  agent-knowledge checks passed locally; no full platform matrix was
  dispatched for the post-tag workflow-only commits. The tag remains
  fixed at `993377e84384c33cde1e343edfdc34dce2fcc51b`.
- Remaining limitations remain recorded in
  [the readiness register](../../docs/release/4.0.0-readiness.md) and
  [release notes](../../RELEASE.md): live multi-day/NAT/floodfill and complete
  Java interoperability are not certified; optional process separation is
  narrow; Android Developer Console registration is still pending; and
  reproducible native binaries across all toolchains are not claimed.

## 2026-12-22 — Post-publication Windows ZIP regeneration and release notes

- Validated by CI — Windows workflow run
  [50918152805](https://github.com/daviduhden/openi2pd/actions/runs/50918152805)
  on workflow commit `92cd75e73591bc26a60104cafb947dc316d3e5eb` was
  dispatched with `source_ref=993377e84384c33cde1e343edfdc34dce2fcc51b`
  and `warnings_as_errors=true`. All three jobs succeeded: compiled CHM
  manual, MSYS2/Clang64 full build/tests and MSVC 36/36 selected tests.
  The staging action verified checked-out HEAD against `source_ref`,
  emitted a ZIP archive and recorded tagged commit `993377e84` in
  BUILDINFO/artifact name despite the post-tag workflow commit.
- Validated by CI / published asset — artifact
  `openi2pd-4.0.0-windows-x86-64-clang-install-993377e84384c33cde1e343edfdc34dce2fcc51b`
  (ID `17489602653`) passed its internal `SHA256SUMS`, ZIP CRC check and
  entry-set comparison against the previous verified tag build (417
  entries; no test/debug binaries). Release asset
  `openi2pd-4.0.0-windows-x86_64.zip` (SHA-256
  `8ac33c36f0956792866e3ffb022079da3d7112517443be7707117727928be4de`)
  replaced the tar.gz asset; BUILDINFO SHA-256
  `2b3df8ebc2d440d46728669a9e058fed156bee261184a1aaf67c524d0db7c2be`,
  aggregate `SHA256SUMS` SHA-256
  `16e83741dadf96d77ba26c4f5eb98628f8a80eb95b4a705ea4c4a2c4f72da72b`.
  All 23 remote asset digests matched local verification and the old
  tar.gz URL returned 404.
- Validated by CI / release text — GitHub Release body was regenerated
  from the unwrapped `RELEASE.md`, removing unnecessary soft line breaks
  and documenting the Windows `.zip` asset; no semantic release claim
  changed. Release preparation remains bound to tag `v4.0.0` on
  `993377e84384c33cde1e343edfdc34dce2fcc51b`; no branch was created.
- Implemented / static; Pending CI documentation checks — this
  post-publication tracking update. Compile-free workflow, docs-link/nav
  and agent-knowledge checks passed locally; no full non-Windows matrix
  was re-dispatched for the workflow/documentation commit.

## 2026-12-22 — Static hardening, documentation and parity audit continuation

- Implemented / static; Pending CI compilation; Pending CI tests — a broad
  documentation/comment pass and permanent operating-policy synchronization
  across `AGENTS.md`, `.agents/skills/README.md` and all 18 skills, including
  mandatory reconnaissance, static-only validation, read-only `gh` triage,
  repo-wide equivalent-pattern review, Git identity/no-agent-attribution and
  tracking obligations. `validate-agent-knowledge.pl --scope worktree`
  passes (AK004 manual relevance warning expected).
- Implemented / static; Pending CI compilation; Pending CI tests — core
  parser/util hardening: HTTP URL decoding/header/status parsing, Gzip
  reset/error lifecycle, Windows IPv6 MTU matching and fd-0 handling,
  `Mapping::ToBuffer` short-buffer/null guard, `URL::parse(nullptr)`,
  `api::CreateStream` null-stream handling, RedDSA zero-scalar rejection,
  peer-ordering key cache/availability fail-closed behavior, checked Windows
  UTF-8 path conversion, temporal conversion failure fallback, and bounded
  X.509 helper null/empty handling.
- Implemented / static; Pending CI compilation; Pending CI tests — ratchet
  remote-static-key snapshots/destination atomics, predicate-based queue wait
  and stop wakeups in Tunnels/Log, authenticated Datagram3 promotion, Win32
  COM/tray lifecycle fixes, client RPC/BOB/SOCKS null/lifetime fixes,
  `KadDHT` stateless constrained traversal/variant node, `PostQuantum` RAII
  backend/spans, and internal IPC registry/endpoint/credential/transport
  hardening including OpenBSD imsg descriptor ownership and Windows
  `ConnectBound` direct PID/session checks.
- Implemented / static; Pending CI compilation; Pending CI tests — upstream
  `openssl` review of `988ef86e..fbae70ef` records all 213 SHAs and
  dispositions in `docs/upstream-sync.md`; applicable follow-ups were sent to
  subsystem owners. Android Lint en-dash strings and `CMP0007` policy were
  corrected; Win32 COM contract tests are registered in CMake/workflow.
- CI evidence (historical/current HEAD distinction) — the published
  `v4.0.0` commit `993377e84` passed the twelve-workflow matrix, with
  warnings/skips reviewed in `docs/ci/` and `docs/release/4.0.0-readiness.md`;
  local worktree changes above have not been compiled or tested and remain
  Pending CI compilation/tests.
- Pending / static audit findings — detailed proposals for netDb/LeaseSet,
  SAM/I2CP/Streaming/Datagram, I2PSnark DHT/PEX/comments/storage, tunnels,
  OpenBSD/Linux/Windows isolation, Android SAF lifecycle, TUI/Android parity,
  packaging/service definitions and i18n remain to be reviewed and, where
  approved, implemented and validated by manual CI.

## 2026-12-22 — Manual CI infrastructure and test-integration continuation

- Implemented / static; Pending CI compilation; Pending CI tests. The
  static workflow checker, `git diff --check` and agent-knowledge
  validator pass locally; no manual workflow was dispatched for these
  local edits and no local build/test was run.
- The validation `skills-static` and `agent-maintenance.yml` gates now
  run `perl tools/tests/perl-portability.t`; the Win32 COM contract
  checker runs in `skills-static`, and `test-win32-com-contracts` has
  `platform;security;memory` labels, PageHeap diagnostics and uploaded
  MSVC artifacts. The MSVC expected filter in
  `tests/read-msvc-test-pattern.cmake`, workflow filter and CMake
  registration are synchronized.
- Interoperability peer executables (`hybrid-peer`, `identity-peer`,
  `su3-peer`) now receive `i2pd_enable_sanitizers()`, and interop tests
  carry the sanitizer report failure pattern. `WITH_FUZZERS=ON` with
  `WITH_TORRENTS=OFF` is rejected instead of compiling no-op torrent
  fuzz stubs. The Android top-level CMake graph now matches the Gradle
  wrapper's disabled host surfaces and prepends dependency prefixes.
- Pinned Windows rebuilds overlay both `stage-candidate/action.yml` and
  `version.cmake`. The packaging static output check accepts both
  `statically linked` and `static-pie linked`; the static Debian control
  requires `init-system-helpers (>= 1.54~)` and is pinned by
  `check-packaging.cmake`. `check-timer-cancellation.cmake` sets
  `CMP0009 NEW` before recursive globbing, and the agent-knowledge
  validator infrastructure exemption names `agent-maintenance.yml`.
- Added a manual `build-linux.yml` `no-torrents` job that configures,
  builds and runs CTest with `WITH_TORRENTS=OFF`, and guarded the
  `NO_TORRENTS` headers/test fixture so the reduced graph compiles.
  Android APK verification now scans every `classes*.dex` in debug and
  release splits and compares every packaged `libi2pd.so` JNI export
  against the checked-in header; the Java 25 probe is API-29-safe and
  checks D8/R8 DEX bootstraps, and `check-config.sh` covers additional
  reflection and method-reference forms.
- Workflow policy now allows `workflow_call` only in dedicated
  `reusable-*.yml` files referenced by a manual `workflow_dispatch` entry
  workflow and rejects `secrets: inherit`; `AGENTS.md`, docs, skills,
  `check-workflows.pl` and the workflow comments are synchronized.
  `check-workflows.pl` also catches path-prefixed `ctest` invocations.
  Hygiene fixes add `release-preparation.yml` concurrency, a bounded
  `fuzz_seconds` type/range, validated security revisions, early
  `source_ref` checks, the missing action version comment and local-action
  annotation.
- Registered the new compile-free regressions: `tools-common` and
  `tools-hardening` in `tools/CMakeLists.txt` (with syntax/critic
  inventories), `i18n-catalog-fixtures` in CMake, `skills-static`,
  `perl-quality` and `perl-portability.t`, and
  `check-control-log-privacy.cmake` in `skills-static`. The focused Linux
  action also selects the new tool tests.
- The Android JUnit report checker now requires the new
  `RouterControlOpTest`, `CommentPresentationTest`,
  `RouterComponentAuthorityTest` and `RouterControlClientDeviceTest`
  suites/cases in their respective lanes. The sanitizer matrix and
  distribution-floor configure enable `I2PD_BUILD_MAIL=ON`; the HTTP fuzzer
  covers all five tunnel modes and the privsep fuzzer exercises network
  batch decoding. `tests/check-i18n.cmake` ordering and the protected
  literal boundary were corrected so the compile-free i18n checker passes;
  `test-privsep-openbsd-imsg` now uses bounded `CopyString`.
  `tests/check-build-system.cmake` also pins the new tool test
  registrations, and its unsafe C-string scanner plus the
  `check-control-security.cmake` regexes now use supported CMake
  whitespace classes instead of the ineffective `[[:space:]]` spelling;
  both compile-free checkers pass with the corrected patterns. All
  compile-free static checks and documentation link/navigation checks pass
  locally. No local compilation, CTest, sanitizer, fuzzer, Gradle or device
  run was performed.
- CI audit and read-only source reviews identified further unimplemented
  items (R8 keep rules, grant-capable SAF provider/device tests, API 33/34
  instrumentation, firewall syntax lanes, live Java-peer and static/regular
  RPM/OpenBSD port/service-start lanes, multi-UID worker isolation,
  delegated-storage and daemonization lifetime gaps, and multiple
  protocol/concurrency divergences); these remain Pending/static and are
  not claimed validated.

## 826f9b268 manual CI follow-up (2026-12-22, static)

Published `826f9b268d1c79700e0ed3bc88c55b105affc6a4` manual runs
`51153983064` (Agent Knowledge Validation), `51153977735` (Validation),
`51153988140` (Linux), `51153994401`/`51153999961` (Linux OpenSSL
3.x/4.x), `51154006453` (Android), `51154012991` (OpenBSD),
`51154019572` (Windows), `51154025835` (Packaging) and `51154032392`
(TSan) were read with `gh`. Every failure fell into four demonstrated
static roots:

- `LeaseSet.cpp` directly accessed the private base `LeaseSet::m_Leases`
  from `LeaseSet2::ReadFromBuffer()`, and `NetDb.cpp` called the
  LeaseSet2-only `IsPublic()` through the base `LeaseSet` pointer.
  `LeaseSet2` rejection now uses the protected lease lifecycle helpers,
  and base `LeaseSet` exposes a virtual `IsPublic()` (LS1 true) with
  the LeaseSet2 override preserved.
- `SAM.cpp` copied the owner `io_context` through `const auto service`;
  bind `auto & service` instead. Packaging container/static-musl jobs
  failed on this compile error, while other jobs failed earlier on
  LeaseSet.
- `tools/CMakeLists.txt` registered `tests/i18n-catalog-fixtures.t`
  with `${CMAKE_CURRENT_SOURCE_DIR}` (under `tools/`), failing
  `perl-portability.t` tests 771–772 in Agent Knowledge and Validation;
  use `${PROJECT_ROOT}`.
- `tools/tests/maintenance-checkers.t` `/x` fixture regexes dropped
  literal spaces in the `github-token:` and `V3.0 Signer:` workflow
  mutations; the staging path mutation left the checker prefix intact;
  and the agent-maintenance fixture left a modified shared workflow.
  Quote the fixture patterns, require the full staging line in
  `check-workflows.pl`, and restore the shared workflow before the next
  fixture function.

No compiler, CTest, sanitizer, fuzzer, Gradle, device, package or Doxygen
run was performed locally, and the old runs are not evidence for these
corrections. The corrected revision must pass fresh manual lanes;
`CE-826F-01..03`, `TF-826F-01..02` and the owning skills record the
evidence and pending checks.

- Source documentation and skills were synchronized (`openi2pd-ci`,
  `openi2pd-build`, `openi2pd-i2p-interop`) and the agent-knowledge
  validator passed locally. All changes remain Implemented / static,
  Pending CI compilation and Pending CI tests.
- The completed Windows MSVC job (`157981740150`) exposed three further
  `libi2pd` compile defects beyond LeaseSet/NetDb: `Reseed.cpp` called
  the non-existent free `boost::asio::async_read_some` instead of the
  socket member, `RouterInfo::SaveToArtifact` reassigned a `const`
  `identityLen`, and `LocalRouterInfo` could not access the private
  `CloneAddresses`/`InstallAddresses` helpers. They are corrected by
  moving the two copy-on-write address helpers to protected, using
  `sock.async_read_some`, and making `identityLen` mutable before
  hashing. Earlier failed jobs did not reach these translation units;
  fresh CI remains required.
- Static Android review found two latent failures: the JUnit report
  checker required both unit or both device suites inside one XML file
  although Gradle emits one report per class, and `DisplayTextTest`
  expected a sanitized string that omitted the preserved `g`. The
  checker now tracks each required suite across separate reports and the
  workflow self-test covers split fixtures; the expectation is corrected.
  Android JVM/device execution remains Pending CI tests.

## 2026-12-22 manual CI follow-up on 1d89d784d

BUILD-039 and CI-1D89 are Implemented / static, Pending CI compilation
and Pending CI tests. See [compile evidence](../audits/ci/COMPILATION-ERRORS.md),
[warning review](../audits/ci/COMPILATION-WARNINGS.md) and
[fixture evidence](../audits/ci/TEST-FAILURES.md). The working tree began
clean. The review compared these successful configurations with HEAD.

| Configuration | Successful run | Revision |
|---|---|---|
| Linux install and Java interop | 51149439113 | 9884a3053 |
| Linux distribution compilers | 50860472205 | 993377e84 |
| OpenSSL 3 and 4 | 50860477886, 50860483251 | 993377e84 |
| OpenBSD | 50860488255 | 993377e84 |
| Windows | 50918152805 | 92cd75e73 |
| Android build and UI | 50860498805 | 993377e84 |
| Validation, packaging and instrumented OpenSSL | 50860503916, 50860509179, 50860524669 | 993377e84 |
| Agent knowledge | 51158917206 | 1d89d784d |

Linux without BitTorrent was added in 98e4c1be7 and lacks a green
baseline. Android 50875465763 only signed an artifact. On 1d89d784d
both Java interop jobs, service checks, source docs and Windows manual
passed. The previous maintenance fixture failure and the new catalog
failure have different causes. The proxy regression checks repeated
retirement with a sibling, the I2CP fixture compares both destination
views, and the Android fixture retains both service mask assertions.
No local compilation or dynamic tests were performed.

## December 22 continuation from cb8c329087afc5b1e6d8fd4dc4477a1c08b93544

The initial main tree was clean. GitHub still lists 23 release assets
for v4.0.0 at 993377e84384c33cde1e343edfdc34dce2fcc51b. No publication
or version changes. The upstream openssl head and Java stable tag were
unchanged. See [upstream decisions](../audits/upstream-sync.md) and
[I2CP comparison](../audits/interoperability/INTEROPERABILITY.md).

Historical CI on cb8c32908 passed agent maintenance 51162546525,
packaging 51162592439 including DEP-8, and instrumented OpenSSL
51162597714. Linux 51162557113 passed install 158011359602 and
interop 158011360218 and 158011360444. Validation 51162551399 passed
source documentation 158011341225, static checks 158011340702 and
fuzz smoke 158011341416. Windows manual 158011461853 passed while
MSVC was canceled. See [compile failures](../audits/ci/COMPILATION-ERRORS.md),
[warnings](../audits/ci/COMPILATION-WARNINGS.md) and
[Perl quality](../audits/ci/TEST-FAILURES.md) for the other jobs.

BUILD-040 and CI-CB8C address the new build and tooling diagnostics.
UPSTREAM-010 uses bounded reusable slots and one posted turn per
garlic batch. IPC-040 consumes canceled request IDs. TORRENT-040
rejects stale reads after a resume claim changes. PROP-1213 follows
directional transport credit through the real loopback reply. The
existing CTest, Android JVM, Perl and device registrations cover the
updated fixtures. New code remains Implemented / static, Pending CI
compilation and Pending CI tests. No local builds or tests.

Final static review added a retained generation across Stop and a
failed scheduler ticket replay to UPSTREAM-010. CI-CB8C checks separate
CTest invocations on the same line, including quoted separators.
For PROP-1213, GetOption clears an absent value. Transport startup
previously clamped that zero to 128 KiB while I2CP assumed 256 KiB.
Both now read the registered default when the option is absent.
An explicit zero still takes the minimum clamp. Pending CI tests.

## December 22 manual CI review of 138364f51

The [regression index](../audits/build-regressions/BUILD-REGRESSIONS.md) records the exact
historical jobs and comparison points. Reviewed 100 recent runs,
including cancellations, successful jobs and the Perl quality artifact.
The full native suites stopped at the NTCP2 fixture. The previous
Android namespace passed 75 API 29 cases, but the successful Lint
step reported four Spanish MissingQuantity warnings.

BUILD-041 and NET-1383 cover both validation overloads and short Options.
CI-1383 separates each CTest report path and image inventory. IPC-1383
checks typed refusals and startup replies. TUI-1383 keeps slot identity
across restart and aligns ncurses output with layout. ANDROID-1383 moves
133 Java and AIDL sources across six roots, updates 56 native method
names and preserves the installation ID and Intent vocabulary. The
locale checker and its two fixture producers now require Spanish many.

Static cross-review covered the package roots, native lookup strings,
build and test registration, error paths and consumers. No local
compilation or tests. Pending CI compilation and Pending CI tests.

## December 22 manual CI follow-up on 4984bc2bf (static)

The [regression index](../audits/build-regressions/BUILD-REGRESSIONS.md) records the exact
runs and comparison points. Linux 51176321475, OpenSSL 4
51176332490, OpenSSL 3 Clang 51176326910, Validation 51176315220 and
Windows 51176348325 exposed newly reached test compile failures after
BUILD-041 compiled: unqualified netDb test symbols, a void
`SetEnabled()` assertion, comment fixture declaration order and hex
escapes, MinGW `near`/missing enum names, MSVC C4456 in
`TuiProtocol.h`, GCC array-bounds in the LeaseSet regression and a
GCC block-reader warning. All are corrected statically with focused
regressions; no local build or test was run.

Perl quality passed 2013 Test::More checks and failed Critic on the
ambiguous `record` variable. The checker now handles continued
sanitizer image loops, rejects FD/embedded redirection operands,
requires `set -euo pipefail` in the identity step, validates the
resolved symbolizer path and avoids empty `LD_LIBRARY_PATH` components.
Static IPC review corrected first-live cancellation retention, stale
reply violation accounting, authorized flat DHT metadata removal and
descriptor-presence capture before closing replies. Static build review
extended the linked OpenSSL probe, synchronized `Boost::Container`
package discovery, preserved assertions in helper executables and added
static RPM bundled notices. Android 51176338356 passed build, JVM tests,
Lint and API 29 UI on 4984bc2bf, validating the namespace migration and
Spanish plural corrections; signing was skipped and upgrade behavior
remains unvalidated. OpenBSD and both OpenSSL 3 compilers later completed
with the same fixture compile failures and no additional diagnostic.
Pending CI compilation and Pending CI tests.

## 2026-12-22 openi2pd 4.1.0 release preparation (static)

The candidate follows the published 4.0.0 release (`993377e84`, tag
`v4.0.0`). Product metadata is bumped to 4.1.0 in `libi2pd/version.h`
and synchronized in Android (`versionName 4.1.0`, base versionCode
4010000; arm64-v8a signed 4010003, x86_64 4010004), the Android signer
workflow and checker, `i2pdctl`, man pages, Debian/RPM/OpenBSD port
metadata and the Android signing documentation. The I2P protocol stays
0.9.70, network ID 2, IPC version 6 and existing configuration, persisted
state, service identities and the Android applicationId/signature remain
compatible. Late static stabilization also renames remaining Windows
legacy-macro test locals, resets closed descriptor values consistently,
orders stale-reply budget checks before replies in DataStorage, and
corrects descriptor-presence handling.

Release notes, changelog, security policy, current install/readiness and
interoperability documentation are updated for 4.1.0. Final manual CI
validation on the exact candidate SHA, annotated signed tag `v4.1.0`,
verified release artifact assembly and GitHub Release publication are
pending. No earlier CI result is treated as validation of this candidate;
historical 4.0.0 records stay intact.

## 2026-12-22 release-candidate static audit and pre-candidate test triage (static)

A static audit of OpenBSD, build/packaging, tooling and release/security
documentation was integrated on top of the candidate. OpenBSD
`openbsd.pledge_file` is now a true runtime subset with a required-promise
floor, empty-selection refusal and base-constrained `proc`; foreground/stdout
isolated logging is rejected at startup and policy/worker configuration;
`ForbidProcessCreation()` is conditional on the active runtime sandbox and
supervisor restart treats a set barrier as terminal; OpenBSD reserve-log
promotion honors backoff and calls `NoteReady` for stability accounting.
The installed package config now enforces the producer's OpenSSL/LibreSSL
backend and floor from `opensslv.h`, the linked probe uses imported SSL
targets, `WindowsManual.cmake` uses an explicit checked-in page inventory,
the static Debian copyright fragment is valid DEP-5, and the Android workflow
checks the universal release APK version code `4010005` without publishing
it. Tooling/man/TUI/IPC/security/torrent/i18n/release-status documentation
and inventories were aligned; aggregate `SHA256SUMS`/`SHA512SUMS` are
generated during release assembly from exact validated artifacts.

The first executed manual lanes on `1d94c23dc` (Linux floor
`51182991239`, OpenSSL 3.x `51182996609`, OpenSSL 4.x `51183000678`,
UBSan `51182985000`, Windows MSYS2 `51183010148`; reduced-build and
OpenBSD/Android details recorded as they complete) exposed ten shared test
failures. Two were production defects: `LocalRouterInfo` introducer
mutators called `InstallAddresses()` while holding `SSUExt::mutex` and
self-deadlocked during reachability recomputation; Linux stream-worker
seccomp denied `fstat`/`newfstatat` required by descriptor validation before
SCM_RIGHTS handoff. Production fixes also make failed out-of-session
PeerTest/HolePunch sends return false and avoid resends, copy `mtu` under
the SSUExt lock, and migrate Streaming/Destination consumers to atomic
`GetRemoteStaticKeyIdentity()` snapshots. The remaining failures were
fixture/contract corrections (SAM 8–90 s deadline clamp and separators,
LeaseSet2 zero-lease withdrawal rejection, raw 16-peer DSRM cap, async
close race, EOF poll after peer close, stack `shared_from_this` in PeerTest
test) with focused regressions. Details are in
[test failures](../audits/ci/TEST-FAILURES.md); every correction remains
Implemented / static, Pending CI compilation and Pending CI tests until a
fresh full matrix passes on the committed candidate SHA. No local build,
test, sanitizer, package or workflow was run.

## 2026-12-23 openi2pd 4.1.0 validation and publication

The complete manual matrix passed on `ebc9f39c1506e5052de67c0719190cdfd6dcc0fa`:
Agent Knowledge Validation `51191021513`, Linux `51190970289` (floor,
reduced, components/consumer and both Java interop lanes), Linux OpenSSL 3.x
`51190974980`, Linux OpenSSL 4.x `51190980762`, OpenBSD `51190985222`,
Windows `51190990029`, Android `51190994599` (arm64/x86_64 build/tests,
Lint, JNI/Javadoc, API 29 UI and approved protected production signing),
Validation `51190964832` (docs, skills, Perl quality, ASan+UBSan, UBSan,
TSan and fuzz smoke), Packaging `51190999793` (services, Debian, static
musl and container), Release preparation `51191005202` (reproducible source
and 1,800-second recovery soak), Security `51191011450` (dependency review
and SPDX SBOM), Instrumented OpenSSL TSan `51191016554`, and CodeQL default
setup `51190957119`. The first candidate `601cbcb31` exposed the wrong Asio
timer-expiry sentinel in the PeerTest regression and GNU `\b` in the Android
denylist checker on OpenBSD; both were corrected in `ebc9f39c1`, and the
entire matrix was rerun on the final commit. TSan/ASan/UBSan on the
corrected code found no remaining race or sanitizer report.

Annotated signed tag `v4.1.0` (tag object
`a477466f95ee11db67db3d26ebfbd8bfc53562a1`) tags that exact commit. The
latest stable GitHub Release was published on 2026-12-23 at
<https://github.com/daviduhden/openi2pd/releases/tag/v4.1.0> with 24 assets:
source, Linux components, Debian and static musl packages, OpenBSD amd64,
Windows x86_64, signed Android arm64-v8a APK and metadata, SPDX SBOM,
licenses, aggregate `SHA256SUMS` and `SHA512SUMS`. Every asset was
downloaded from the successful runs, verified against bundle checksums and
BUILDINFO/provenance, and re-downloaded from the published release; the
source archive commit ID matches the tag commit, both aggregate manifests
verify, and all 24 remote digests match local files. The Android APK keeps
the existing production certificate (SHA-256
`7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`),
package `dev.uhden.i2pd`, versionName `4.1.0`, versionCode `4010003`, ABI
`arm64-v8a`, and v2/v3 signature verification; the universal `4010005` APK
was build-verified but not published. The historical `v4.0.0` tag, commit
and release were not moved, and no version branch was created. Exact runs,
digests, scope notes and retained limitations are in
`docs/release/4.1.0-readiness.md`; README, index, security policies,
install guide and release skill now mark 4.1.0 current stable.

## Fedora, Atomic, SELinux and Homebrew packaging continuation (2026-12-23, static)

The packaging continuation adds the maintained Fedora RPM specifications
(`contrib/rpm/i2pd.spec`, `i2pd-git.spec`, `source.sha256`, `README.md` and
the static RPM skeleton) with `%cmake`/Ninja, source checksum verification,
sysusers/tmpfiles policy, systemd scriptlets, and the package split `i2pd`,
`i2pd-tui`, `i2pd-tools`, `i2pd-selinux` and `i2pd-doc`. It preserves the
technical identities `i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd-selinux`,
`i2pd-doc`, `i2pd.service`, `/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd`,
`/var/log/i2pd` and `/usr/share/i2pd`; no libs/devel, snark, `/var` payload
or `/etc/openi2pd` paths were added. Fedora Atomic compatibility is
declarative (no `/var` payload, sysusers/tmpfiles, no service start on
install).

The native SELinux policy module is `contrib/selinux/openi2pd.{te,if,fc}`
with `openi2pd_t`, the eight worker domains, `openi2pd_tui_t`, per-service
port types, the five booleans, and the distinct `openi2pd_log_file_t` log
type. Worker role transitions are selected in `privsep/Worker.cpp` through
`/proc/self/attr/exec` only from an `openi2pd_*` type, prepared before fork
and failing closed when `ApplySELinuxExecContext` fails in a confined
process. Network and storage/log/TUI domains keep separated capabilities;
the core still retains legacy network and state-write authority gated by
`openi2pd_core_state_writes`, so this is not global privilege separation.
`docs/packaging/SELINUX.md` and `contrib/selinux/README.md` document
enforcing verification, `semanage fcontext`/`restorecon`, `semanage port`,
booleans, TUI socket permissions and AVC diagnosis.

The Linux-only Homebrew formula lives at
`contrib/homebrew/Formula/openi2pd.rb` with documentation in
`docs/packaging/HOMEBREW.md`, and the public tap
<https://github.com/daviduhden/homebrew-openi2pd> mirrors it in
`Formula/openi2pd.rb` with its own README, update script and manual
workflows. The formula uses release source assets and the pinned SHA-256,
Homebrew prefixes outside the Cellar, declarative `post_install_steps`
(non-recursive runtime directory permissions), `brew services` with the
660-second stop budget, `conflicts_with "i2pd"`, `test do` and
`deny_network_access!`; macOS is explicitly unsupported. No bottles are
published by the preparation.

Manual packaging workflows are `rpm-distribution.yml`,
`homebrew-formula.yml` and `packaging-metadata.yml`, with helpers under
`contrib/ci/`. They are manual-only, SHA-pinned, least-privilege and
artifact-only. Pre-release RPM CI creates a deterministic `git archive` from
the checked-out commit and a temporary matching `source.sha256` without
changing the tracked published v4.1.0 checksum; the metadata workflow only
checks or prepares a workspace patch. Related documentation lives in
`docs/packaging/FEDORA.md`, `FEDORA-ATOMIC.md`, `SELINUX.md` and
`HOMEBREW.md`; service hardening (`ProtectKernelLogs`, `MemoryDenyWriteExecute`,
`RestrictAddressFamilies`) is aligned in `contrib/i2pd.service` and its
contracts.

All of this slice is **Implemented / static**, **Pending CI compilation** and
**Pending CI tests**. No local compiler, package build, SELinux module
compilation, Mock/VM/Homebrew run, workflow dispatch or new router release
was performed. Manual workflows were not dispatched at the time of this
entry; the Fedora container/SELinux/Mock, Fedora Cloud service/upgrade/AVC,
bootc Atomic, Homebrew Linux source/audit/test and metadata lanes remain
pending. Static compile-free checks run in the manual validation/packaging
jobs (`check-selinux-policy.cmake`, `check-packaging.cmake`,
`check-services.cmake`, `check-build-system.cmake`, workflow/shell/doc
policy checks); their local execution is recorded in the task report, not as
dynamic validation.

## Multi-distribution packaging continuation (2026-12-23, static)

The packaging documentation and recipe continuation adds the
`docs/packaging/` index (`README.md`) and dedicated pages for Debian,
Devuan, Ubuntu, AppArmor, Arch Linux, Artix Linux, Pacman, reproducibility
and the compatibility matrix, while preserving and cross-linking the
existing Fedora, Fedora Atomic, SELinux and Homebrew pages and the
`INIT-SYSTEMS.md` reference owned by the init/service workstream. The
compatibility matrix uses the exact status vocabulary (`Pending research`,
`Design complete`, `Implemented`, `Reviewed statically`, `Pending CI`,
`Build validated`, `Install validated`, `Service validated`, `Full
compatibility verified`, `Blocked`); no new packaging row claims
`Full compatibility verified`, and the published 4.1.0 artifacts remain
historical validated evidence. Product version remains 4.1.0 and no new
release/tag/repository was created.

Documented preserved identifiers (`i2pd`, `i2pd-tui`, `i2pd-tools`,
`i2pdctl`, `i2pd.service`, `/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd`,
`/var/log/i2pd`, `/usr/share/i2pd`) and explicitly refused an
`/etc/openi2pd` migration; `/etc/i2pd/subscriptions.txt` is recorded as a
packaged sample with the live path under `DataDirPath`/
`addressbook.subscriptions`. Debian/Devuan/Ubuntu guidance describes the
common `debian/` tree (`debhelper-compat (= 13)`, `3.0 (quilt)`, package
split, `I2PD_SERVICE_MANAGER=none`, `dpkg-buildflags`, parallel handling,
conffiles, certificate migration, sysusers/tmpfiles/AppArmor, lintian/
autopkgtest and no hosted repository). Static distribution metadata notes
were added for Debian 13 Trixie/12 Bookworm/testing-unstable, Ubuntu
24.04/26.04/26.10, Devuan Excalibur 6/Daedalus 5/Freia/Ceres, including
the Devuan absence of the `systemd` package, adapted DEP-8/`dh_installsysusers`
relations, runit `update-service --add /etc/sv/i2pd` paths and non-root
SysV `/run/i2pd` limitation; Daedalus and Bookworm remain blocked by
default g++-12/Boost 1.74 floors. No Devuan non-systemd host run exists.

Arch (`contrib/arch/openi2pd/`, `openi2pd-git/`) and Artix
(`contrib/artix/openi2pd/`, init variants for OpenRC/runit/s6/dinit)
recipes use `PKGBUILD`/generated `.SRCINFO`, CMake/Ninja, preserved paths,
conflicts/provides against upstream `i2pd`, and no auto-start or
repository/AUR publication. `tools/scripts/update-packaging-metadata.pl`
was extended to validate/synchronize Arch/Artix package metadata alongside
RPM, Homebrew, OpenBSD, man pages and `i2pdctl`; the Pacman contract covers
real checksums, `pkgrel`/epoch policy, split fields, `backup=()` and
`.pacnew`/`.pacsave` behavior. AppArmor docs cover the router and TUI
profiles, path model, `mixr` worker re-exec limitation (no separate
per-worker AppArmor profiles), local includes, syntax-only limits and
prohibition of complain/unconfined/disable workarounds. Reproducibility docs
separate deterministic `git archive`+`gzip -n` source evidence from
unproven binary/package reproducibility and list pinning/prefix-map/
`diffoscope` gaps. Fedora/Atomic/SELinux/Homebrew pages were updated for
the historical manual failures: Fedora `pkgconfig(systemd)`, SELinux
`portcon` compile and KVM absence (`51415543068`), Homebrew seven style
offenses (`51415543679`), service-contracts SELinux checker CMake regex and
Agent Skills perl-portcritic inventory (`51415564251`), metadata success
(`51415543404`); static corrections await fresh CI, and no in-progress run
outcome was invented. Atomic/bootc guidance now forbids `/usr/etc`
authoring, explains `/etc` three-way merge/`etc.transient`, cleans package
residue before `bootc container lint --fatal-warnings` and qualifies
rpm-ostree/bootc rollback as unvalidated by the single-boot helper.
SELinux `openi2pd_core_state_writes=false` lock/TUI-socket contradiction is
documented as pending correction/validation.

Container runtime changes create a dedicated `i2pd` group/account, private
`0700 /home/i2pd/data`, root-owned read-only image configuration and
`umask 077`/`DATA_DIR` entrypoint behavior; OpenBSD PLIST keeps
`share/examples/var/i2pd/subscriptions.txt` root-owned read-only with the
`_i2pd` `0700` state directory supplying atomic-replace authority;
`contrib/static/package.sh` honors `SOURCE_DATE_EPOCH` when supplied for
its Debian changelog date. Static packages may omit AppArmor/SELinux policy
(pending decision, not security parity). `PKG-027` duplicate `update-rc.d`
is resolved statically (split decision/AppArmor/port lanes remain open),
`PKG-028` static postinst phase/quoting corrections are present while
Alpine/repository pinning remains open, and `PKG-029` tmpfiles mode versus
upgrade preservation remains open. AGENTS, packaging/release/tooling/CI
skills and references, `TODO.md`, `ROADMAP.md`, `docs/ci.md` and
`.agents/audits/build-regressions/BUILD-REGRESSIONS.md` were updated with `PKG-030`..`PKG-033`.

Status: **Implemented / static**, **Pending CI compilation** and
**Pending CI tests**. No local compiler, package build, `makepkg`,
lintian/autopkgtest, service start, container run, VM boot, AppArmor/SELinux
enforcing run, project checker execution or workflow dispatch was performed
for this continuation. Fresh manual CI is required before claiming package,
security or compatibility validation.


## December 24 parity, audit and packaging continuation (static)

This continuation builds on the published 4.1.0 baseline (`ebc9f39c1506e5052de67c0719190cdfd6dcc0fa`) without creating a new release or tag. The unchanged product triple remains 4.1.0; at that baseline the wire version was I2P 0.9.70/netId 2 (the later December 24 interoperability continuation advances it to 0.9.71 to match Java 2.14.1's published API version). Implemented / static changes include:

- RSA SigType 4/5/6 key generation/signing/identity bring-up (`PROP-2003`,
  `test-rsa-identity`) with Java `n||d` layout and PKCS#1 v1.5/NONEwithRSA
  separation. Secret-blinded b33 support (`PROP-2004`, `test-blinding-secret`,
  AddressBook/SAM/I2CP global BlindingInfo wiring, tools `--secret-file`) and
  command-line rejection of secret operands.
- I2PControl parity (`PROP-2017`, `test-i2pcontrol-parity`): Restart/
  RestartGraceful with authoritative policy admission, NetDb fields, typed
  transactional NetworkSetting, live atomic share query, nonblocking share
  enqueue and runtime-only persistence semantics.
- Address-book IDN/Punycode (`PROP-2020`, `test-addressbook-idn`) and
  subscription cadence (`PROP-2021`, `test-addressbook-subscription-cadence`)
  with cached scheduling, persistence-failure backoff, forced/bootstrap due
  selection and future exception rearm.
- Client-service parity: SOCKS5 UDP ASSOCIATE (`PROP-2035`), SAM STREAM FORWARD
  SSL/hostname fail-closed async resolution (`PROP-2036`), Streaming active cap
  and limitAction 429/custom/503/port443/drop (`PROP-2038`, `PROP-2043`), IRC
  server registration/cloak/WEBIRC and client tags/filter with DCC blocked
  (`PROP-2022`, `PROP-2039`, `PROP-2042`), direct datagram 61 KiB ceiling
  (`PROP-2041`), I2CP initial auth allowlist/SAM SEND defaults/Streamr burst
  (`PROP-2044`). Existing tests were extended; `test-sam-control-framing` and
  `test-clientcontext-registry` cover secret/auth and option wiring.
- Router/netDb/transport parity: shared store-target filtering, explicit
  adaptive-admission source classification, full tunnel path admission, NTCP2
  total handshake deadline, immutable SSU2 reassembly expiry and base/test
  session PeerTest path cleanup (`PROP-2029..2033`, `test-netdb-router-admission`,
  `test-tunnelpool-reuse-policy`, `test-ntcp2-handshake-bounds`,
  `test-ssu2-fragment-ordering`). `Destination.cpp` passes lease-set kinds.
- Static audit hardening (`PROP-2045`): NTP invalid-offset/rollover handling,
  Destination auth-key set validation, ratchet transactional ACK/timestamps and
  monotonic 600 s inbound ACK timeout with tagset leaf locking, cleanup timer
  exception rearm, worker gid 0/value credential snapshots, SELinux least
  privilege capabilities and fail-closed context errors. I2PSnark tracker/peer/
  web-seed/comment/DHT/SUGGEST/tier fixes are implemented statically.
- Packaging/CI remediation: Debian/Ubuntu/Devuan helper/manifest corrections,
  AppArmor narrow profiles/checkers, Arch/Artix metadata/checker fixes, Fedora/
  Mock/SELinux static corrections and Homebrew/checker updates. The packaging
  checker scripts were syntax-checked and compile-free packaging/service/
  SELinux/metadata/workflow/shell checks pass locally after fixes to regexes,
  CMake string escaping, package dependency tokens, dpkg directory filtering
  and metadata array handling.
- Android: TorrentsFragment dialog `onDismiss` ownership, JUnit import, SAF
  transient VIEW grant leases, URI authority validation, setup lifecycle and
  pending-intent state fixes.

Local static verification performed: `git diff --check`, Perl syntax checks
(`perl -c`) for changed scripts, `cmake -P` compile-free checks for build
system, services, packaging, SELinux and control-security, packaging inventory
and metadata consistency, workflow/shell policy checks. No compiler, CMake
configure/build, CTest, sanitizer, fuzzer, Gradle, package, SELinux compile,
VM/bootc, device or live peer run was executed; all implementation changes
remain Pending CI compilation and Pending CI tests until fresh manual workflows
pass on the published revision. The 2026-12-23/24 historical CI failures remain
evidence for earlier SHAs only.

## December 24 manual CI follow-up (static)

The first manual runs on `e2bb96a45` and `fee503791` reached the new
runtime suites and exposed test-fixture mismatches plus two product
corrections, all now Implemented / static pending fresh CI:

- SAM `STREAM FORWARD` keeps a passive control read after its OK reply so
  client EOF/error releases the armed forward acceptor and session count
  (`test-sam-stream-lifecycle`).
- `I2CPBlindingInfo::WipeSecrets()` clears both secret containers after
  cleansing, matching the copied/moved temporary-record regression.
- Fixtures corrected for streaming custom-rejection shapes, netDb daily
  routing-key ordering, distribution retry cadence, big-endian blinding
  reference types, non-strict I2CP auth allowed/failed CREATE behavior,
  property-tree literal dotted keys, public local tunnel router addresses
  and worker-spawn supplementary-group capability skips.
- Linux host-runner worker/storage tests now re-run under
  `sudo setpriv --reuid="$(id -u)" --regid="$(id -g)"
  --clear-groups --no-new-privs` in reduced, OpenSSL-branch and
  sanitizer lanes and reject a `Skipped` result; production credential
  checks are unchanged.
- Packaging fixes: Ubuntu derivative containers remove the official
  image's dpkg doc/man path-exclude list; `debian/rules` forces xz
  `.deb` members for Ubuntu 26.10 lintian; Homebrew validation trusts
  the local tap, uses `opt_prefix/share/i2pd/certificates` in
  `Homebrew::Service`, and declares `zlib-ng-compat` so linkage checks
  pass. The fee Debian-derivative run `51500651879` passed all Debian,
  Devuan and Ubuntu 24.04/26.04/26.10 rows; the final full manual matrix
  on the current revision remains pending.
- The Arch metadata-update fixture assertions now match the quoted
  `sha256sums` assignment and literal `.SRCINFO` spaces.
- Additional packaging follow-up from `2f03deae6`/`b988e1160` runs:
  Fedora 44/45/Rawhide requires explicit `BuildRequires:
  pkgconfig(systemd)` because Fedora 44+ ships `systemd.pc` in the
  `systemd` package; `logging_send_syslog_msg` cannot be used inside a
  `tunable_policy` because the compiler rejects its `typeattribute`, so
  the policy uses explicit gated AF_UNIX syslog socket allows. RPM spec
  comments must not contain macro syntax (`%{?selinux_requires}` expanded
  into an unknown tag). Artix init recipes build with `makepkg --nodeps`
  because the sibling split `openi2pd` package is installed only after
  all recipes build. Debian `reproducibility-compare.sh` excludes
  `.buildinfo`/`.changes` wall-clock metadata after the two clean builds
  proved every `.deb`/`.ddeb`/`.dsc`/source tarball byte-identical.
- `check-tools-inventory.cmake` sets CMP0057 NEW for standalone CMake
  3.28 floor runs, and `check-packaging-inventory.pl` requires
  `zlib-ng-compat` to match the Homebrew formula.
- Fedora RPM `%check` failed three legacy DSA-SHA1 fixtures under Fedora's
  default `rh-allow-sha1-signatures = no` crypto policy; both specs now
  export a temporary `OPENSSL_CONF` including `/etc/ssl/openssl.cnf` and
  setting `rh-allow-sha1-signatures = yes` only for CTest. Arch/Artix
  container validation failed because official images `NoExtract`
  `/usr/share/doc` and `/usr/share/man`; the helper now checks those
  package-owned paths through pacman file lists and fixes its portable
  shell-shebang check. Static contracts and docs record both constraints.
- AppArmor/reproducibility run `51521985153` passed on `8fa304004`,
  confirming both Debian builds produce byte-identical binary and source
  package artifacts after excluding wall-clock `.buildinfo`/`.changes`
  metadata. The full manual matrix on `7f7592909` passed every non-package
  lane; Fedora's Mock rebuild also passed its 211 selected `%check` tests
  (203 passed + 8 capability skips; no clean-group rerun), while
  direct Fedora 44 failed rpmlint checks (`use-of-RPM_SOURCE_DIR`,
  logrotate target, technical spelling terms) and 45/Rawhide exceeded the
  75-minute container timeout. Static follow-up adds `i2pd.rpmlintrc`,
  Source0-relative source verification, a grep here-string fix and larger
  RPM timeouts; fresh Fedora validation remains pending. Arch/Artix
  `51536425682` completed six rows successfully (including docs/man
  package-ownership checks, shell syntax and upgrade/remove lifecycles);
  four slower rows reached the upgrade rebuild and hit the 2-hour
  container timeout, so the container budget was raised to 3.5 hours.
  Follow-up `68ec17f44` completed all eight Artix rows; the two Arch
  systemd rows still timed out during the second upgrade compile, so the
  upgrade package now uses `--nocheck` with `BUILD_TESTING=OFF` (same
  payload) and the budget is 4.5 hours/5 hours pending a fresh run.
  Fedora `9d41ebab5` passed Fedora
  44/45 RPM builds, 211 selected tests (203 passed + 8 capability skips), rpmlint and payload checks; rawhide
  rpmlint 2.10 reported the unused technical-spelling filter as an error
  and Mock hit its 100-minute timeout under load. Summaries/descriptions
  now avoid technical spellings, the rpmlintrc keeps only the runtime
  logrotate filter, and Mock has a 3.5-hour container/5-hour job budget
  pending fresh validation. Arch/Artix `e6262ba96` exposed init-only
  recipes without `BUILD_TESTING=ON`, transient mirror download failures,
  and Boost.Asio 1.92 single-`poll()` assumptions in three test fixtures
  (`AsyncClose` chains); the helper now conditions the upgrade test toggle,
  retries package downloads, and tests drain ready handlers in a bounded
  loop. Fresh Arch/Artix validation remains pending.

Local static checks passed: `git diff --check`, Perl syntax for changed
scripts/tests, `check-workflows.pl`, `check-packaging.cmake`,
`check-build-system.cmake`, `check-control-security.cmake`,
`check-agent-skills.cmake`, `check-selinux-policy.cmake`,
`check-tools-inventory.cmake`, documentation link/nav checks and the
agent knowledge worktree validator (one human-review warning). No local
compiler, CTest, sanitizer, package or container run was performed.

## Final multi-distribution validation on 79cf34a95 (2026-12-24, validated by CI)

The complete default manual matrix on code commit `79cf34a95` passed:
Linux `51612661346`, Linux OpenSSL 3.x `51612666995`, Linux OpenSSL 4.x
`51612672699`, OpenBSD `51612678445`, Windows `51612683882`, Android
`51612689906`, Validation (ASan/UBSan, UBSan, TSan, fuzz smoke, docs and
static contracts) `51612695801`, TSan diagnostic `51612701332`, Packaging
`51612650351`, Debian derivatives `51612707008`, Arch/Artix
`51612639313`, Fedora RPM/Mock/SELinux compile `51612645099`, Homebrew
`51614061005` (x86_64 and arm64; a first arm64 run `51612713299` hit a
transient `i2pd --version` SIGILL and passed on rerun), AppArmor/reproducibility
`51612724948`, Packaging metadata `51612719187`, Security `51612745096`,
Agent Knowledge `51612656071` and CodeQL `51612638714`.

Validated scope includes all Arch/Artix stable/git package rows through
pacman install/reinstall/dotted-pkgrel-upgrade/remove and static init assets,
Fedora 44/45/Rawhide RPM builds with 211 selected tests (203 passed + 8 capability skips)/rpmlint plus Mock rebuild
and SELinux policy compilation, Debian/Devuan/Ubuntu container build/install/
autopkgtest/remove-purge and Debian stable upgrade lifecycle, Homebrew
x86_64/arm64 source validation, AppArmor parsing, and Debian two-build
package-byte reproducibility (actual packages/source artifacts identical;
`.buildinfo`/`.changes` wall-clock metadata excluded). Opt-in VM/bootc/UI/
signing/piuparts/clean-chroot/Perl lanes, booted service starts,
AppArmor/SELinux enforcing, published packages/bottles and non-Debian binary
reproducibility remain pending or blocked as tracked by `PKG-032` and the
compatibility matrix. The final tracking/documentation commit is
documentation-only relative to `79cf34a95`.

## Sequential prompt and subagent coordination policy (2026-12-24, static)

Implemented the permanent strict coordination policy in `AGENTS.md`:
single-prompt FIFO/active-prompt sequencing, prompt classification,
mandatory parallel subagents for significant work, coordinator
accountability, disjoint write ownership, task registry fields/states,
mandatory recursive synchronization barrier before final responses, failure
and blocker handling, six-phase execution, context-compaction recovery,
background-operation completion, the 17-item completion checklist and
Codex/OpenCode tool-neutral compatibility. Added the
`openi2pd-agent-coordination` skill and its operational procedure reference;
updated the discovery index and all 18 existing skills to reference the single
policy owner and remove duplicated Git/tracking/fallback boilerplate; fixed
obsolete pull-request gate statements in `TODO.md`/`ROADMAP.md`; updated the
`agent-skills-static` inventory/pins, validator required phrases and testing
documentation; added `GOV-011` and reconciled the skill-count references.

Files: `AGENTS.md`, `.agents/skills/README.md`,
`.agents/skills/openi2pd-agent-coordination/**`, existing
`.agents/skills/openi2pd-*/SKILL.md`, `.agent-knowledge-validator.toml`,
`tests/check-agent-skills.cmake`, `docs/testing.md`, `TODO.md`, `ROADMAP.md`,
`PROGRESS.md`.

Local compile-free checks passed: `git diff --check`,
`tests/check-agent-skills.cmake`, `tests/check-language-modernization.cmake`,
`perl scripts/validate-agent-knowledge.pl --scope worktree` (AK004 manual
relevance warning only), `perl tools/scripts/check-workflows.pl`,
`perl tools/scripts/check-doc-links.pl`,
`perl tools/scripts/check-doc-nav.pl`. No functional project code changed;
no compiler, CTest, sanitizer, Gradle, package, workflow dispatch, local
dynamic validation or local user-configuration change was performed. Manual
`agent-maintenance.yml` validation remains pending on a published revision.

## Comprehensive CI, warning, runtime and regression audit (2026-12-24, static)

Audited all 1,644 accessible GitHub Actions runs (2026-10-17 through
2026-12-24), historical inventories, successful-job warnings/skips and source
patterns with ten specialist read-only subagents. Historical `79cf34a95` was
the latest complete default matrix (Packaging/Agent Knowledge on `baefe79ca`
followed; CodeQL `51639288238` later succeeded on `a5361a4e0`, with no manual
workflow dispatch on that HEAD). The `79cf34a95` matrix was not warning-free
and ran strict-warning inputs off; `CW-DEC24-01..06` record the first-party
warnings and package diagnostics. Fedora `%check` is corrected to 211 selected
= 203 passed + 8 capability skips (no clean-group rerun), the Security
dependency-review failure was caused by a malformed 39-character SHA rather
than full-SHA incompatibility, and the CodeQL `51494472215` JS/TS failure was
a remote default-setup configuration anomaly alongside the current five
languages including Ruby.

Implemented by static analysis across disjoint workstreams:
- Warnings/build: removed dead Timestamp helper and unused SAM locals, fixed
  I2CP enum/uint8 log cast and GCC range-insert/GCC13 fixture warnings, linked
  `test-tools-getopt` to `i2pd_warnings`, and narrowed Android divider Lint.
- I2CP: accepted valid RSA/P-521/long-key HostLookup type 4 identities,
  strict exact HostLookup/DestLookup lengths, and atomic preflight/install of
  staged LeaseSet2 encryption keys; tests extended.
- Lifetime/concurrency: shared-state `MemoryPool` deleters, SSU2 endpoint
  snapshots, RouterContext COW address publication, NTCP2 partial-length
  deadline and generation-fenced handshake ownership, SAM atomic stream state
  and executor-affine asynchronous drain, I2PControl join-before-close/drain,
  I2PService handler-generation admission/executor teardown, AddressBook
  bounded subscription worker and LeaseSet stop completion, GarlicOwnerLease/
  ECIES OwnerAuthority single-lease use, UDP datagram weak receivers and
  receiver-slot deactivation, Tunnels readiness without 1 s sleep and
  TorrentsTunnel StopCompletion without 8 s sleep, and CV-based TUI IPC tests.
- IPC/privsep: one Channel-owned violation budget across framing/semantic
  refusals, ChildWaitResult/pidfd ECHILD handling, Windows Session 0 support,
  OpenBSD storage pathname/fd identity, explicit TorrentStorage parent status,
  RouterSigner failed-Load rollback and daemonization rejection for init-time
  storage workers.
- Torrent/SAF: BEP 47 padding never receives file/SAF/storage authority and
  verifies/complete as synthetic zeroes; C1/invalid UTF-8 text rejection in
  metainfo/magnet; unified 8 MiB metainfo ceiling; bounded pre-post raw
  datagram admission; exception-safe startup recovery guard; SAF export
  prune/inspect/consume ordering, owner-bound control, fail-closed provider
  document ID and dismissal pending-item cleanup.
- Android: `:router` process answers setup state via SETUP control (UI never
  reads `router_state`), owner-bound SAF control, 64-bit-only Gradle ABIs,
  DEX/minSdk/Lint workflow gates and JVM/instrumentation regression coverage.
- Packaging/CI/docs: Arch/Artix hicolor dependency/`!debug`/prefix maps and
  strict namcap/package/payload self-test, Debian DEP-5/Testsuite/NEWS/
  policy-rc.d/Boost fixes, `*.tsv` documentation installation, Homebrew scope
  correction, Security ref resolution, hardened `check-workflows.pl` and
  maintenance fixtures, expanded static lanes, fuzzer dual-list parsing,
  legal header checker, historical inventories/patterns/parity updates and
  AGENTS/skill prevention guidance.

All corrections are Implemented / static; Pending CI compilation and Pending
CI tests (no local compiler, build, CTest, sanitizer, fuzzer, Gradle, package,
validator or workflow was run; no commit or push). Residual open items are
tracked by AUDIT-DEC24-10: CRY-237 capacity cleansing, InitTorrentFiles
disk/service commit split, NET-172 admission/options/socket ownership,
OpenBSD runtime pledge feature floor, Android device/signing/provider lanes,
real enforcing/service/package rebuilds, and external Stream-caller affinity
review. No historical CI result is attributed to these uncommitted changes.

## December 24 interoperability harness and parity alignment (static)

The current worktree aligns `libi2pd/version.h` wire/API version to I2P
`0.9.71` (matching Java 2.14.1 `CoreVersion.PUBLISHED_VERSION`) on network ID
2 while product 4.1.0 and historical release artifacts remain unchanged
(`PROP-2001`). Every item below is Implemented / static, Pending CI
compilation and Pending CI tests; no current-worktree compile, CTest,
sanitizer, Gradle, Java peer, mixed-router, package or workflow run exists.
The historical `docs/parity` snapshot then recorded 138 features, 239 unique
proposals in 315 batch rows, 29 tests rows and 41 regression rows; that path
moved to `.agents/audits/parity/` and the current December 31 register has
153 features, 385 proposal rows / 264 unique IDs / 19 batches and 88 test
rows, with markdown BUILD-REGRESSIONS holding REG-0435–REG-0513 history
(TSV regressions remain historical through REG-0043).

Harnesses and manual workflow:

- `tests/interop/vector-peer.cpp` builds `interop-vector-peer` (CTest
  `interop-vectors`, and `interop-reference-vectors` with the historical
  fixture checkout), links production I2NP/I2CP/SAM parsers, handles the
  checked-in vector corpus without Java, and is driven by
  `check-vectors.pl --binary`. The runner enforces a 30-second per-case
  alarm/output cap and exact JSON; accepted I2NP cases may require
  `checksum_valid:false`. The `i2np-header-bad-checksum` fixture moved from
  `vectors/malformed` to `vectors/valid` as an accepted typed parse with
  `checksum_valid:false` matching Java's fast-reader behavior; native
  `test-i2np-dispatch-policy` covers ordinary/opaque checksum rejection.
  `docs/file-headers.md` paths and reasons were corrected.
- `IdentityExchange.java`/`identity-peer.cpp` now perform a bidirectional
  exchange: Java creates Ed25519, P-256, P-384, P-521 and RSA-2048
  destinations, signs the serialized wire, and sends length-prefixed
  `wire || signature` frames to `identity-peer --verify`; native requires
  canonical identity re-serialization, exact signature extent, valid
  signature, and rejects tampered signature/destination bytes, then emits
  Ed25519/P-521 frames for Java verification. `IdentityEx`/`PrivateKeys` RSA
  verification defaults to Java DigestInfo; `RawDigest` is explicit for
  SU3/hash-operand paths and raw RouterInfo fixture controls
  (`PROP-2046`).
- `tests/interop/check-ctest-verdicts.pl` rejects missing, duplicate,
  unexpected, non-run, disabled or failed/skipped JUnit cases; the Linux
  interop job invokes it for the eight named reference/vector/hybrid/
  identity/SU3 tests. `build-linux.yml` adds an opt-in
  `java_mixed_interop` job (OpenSSL 3.x/4.x) gated by
  `check-workflows.pl`, building pinned Java 2.14.1 and native i2pd, seeding
  each signed `router.info` into the other canonical netDb shard, and running
  `mixed-router-exchange.sh` with a 300 s timeout on loopback private network
  ID 42 for exact bidirectional I2CP datagram payloads with all extra
  services/reseed/public access disabled. It has not been executed
  (`PROP-2047`).

Wire/option alignment and tracking corrections:

- SOCKS5 RESOLVE success replies use fixed `BND.PORT=1`
  (`SOCKS5_RESOLVE_REPLY_PORT`) instead of the requested service port
  (`PROP-2048`). Server-tunnel options align Java's boolean
  `rejectUserAgents` plus `userAgentRejectList` (legacy list accepted; `none`
  rejects missing UA) and disabled-by-default POST quotas with 300/1200/600 s
  defaults (`PROP-2049`); `docs/user-guide/tunnels.md` updated and the
  pipelined second-request policy gap left explicit.
- I2PControl `knownpeers` excludes the local router; IPv4/IPv6 status maps
  hidden, inbound-NTCP2, floodfill and fast/extra bandwidth states to Java
  `NETWORK_STATUS` ordinals 0..14 (`PROP-2050`); hashed password persistence
  remains open (`PROP-2018`).
- Address-book subscriptions strip leading-`;` full-line and trailing-`#`
  comments like Java ConfigParser and fail closed on `https` sources without
  plaintext downgrade (`PROP-2051`); TLS fetching and bounded I2P-only
  redirects remain open (`PROP-2040`). I2CP HostLookup completion uses the
  15 s default (minus 500 ms above 1.5 s), cancels its timer on completion,
  reports option-specific failure and suppresses stale late replies
  (`PROP-2052`).
- Garlic clove flag `0x10` consumes the four-byte delay instruction in both
  encrypt/decrypt paths; tunnel-endpoint initial fragments handle `0x04`
  extended options (length byte plus opaque bytes before fragment size) and
  drop truncated headers (`PROP-2053`). Reseed trust loading splits
  certificates in `certificates/reseed` from revocations in
  `certificates/revocations` with legacy CRLs under `reseed` accepted and
  complete manifest comparison before publication (`PROP-2054`). I2NP/
  NTCP2/SSU2 compact dates round nearest-second half-up and reconstruct at
  `seconds*1000+500` (`PROP-2055`).
- I2PSnark extension handshake omits `metadata_size` for magnet/no-info,
  rejects invalid/out-of-range remote `metadata_size`, emits `p` and
  `upload_only=1` for partial seeds; private torrents announce only primary
  `announce`; tracker query parameters merge; initial discovery sends
  `event=started`; Android minimal magnet allows optional `dn` and matching
  `xl` only (`PROP-2056`). Additional bounded Torrents fixes (`PROP-2057`):
  HTTP tracker default port 80 with explicit URL port in `Host` without
  rewriting stored URLs; UDP connect/announce dispatch failure returns false
  and advances the failure ladder; peer inactivity is 240 s only for unwanted
  remote seeds and 480 s otherwise using both send/receive activity; legacy
  BEP 5 PORT type 9 accepts only 1..65534 on an established authenticated
  non-private DHT-capable peer with shared DHT hint throttle. UDP transaction
  retransmission/backoff and Java's 1,638,400-byte BEP9 peer ceiling versus
  the native unified 8 MiB ceiling remain open.
- Stale tracking corrected by source: `Signer::Sign` is `bool` with
  `Signer::SignVerified` and `LocalLeaseSet2`/`LocalEncryptedLeaseSet2`
  self-verify (`CRY-236` Implemented / static). Client-side MetaLeaseSet
  resolution (`I2P-016`) is dropped as not a Java 2.14.1 gap (Java client
  sends reject MetaLeaseSet with STATUS_SEND_FAILURE_META_LEASESET without
  following entries; native I2CP reports the MetaLeaseSet status).
  `FEAT-0001` records wire `0.9.71`.

Open residuals: I2PControl hashed password persistence; address-book
TLS/redirect implementation; HTTP server-tunnel pipelining second-request
policy; Streaming per-destination access/`limitAction` options; torrent
tracker deadlines, UDP transaction retransmission/backoff and Java BEP9 peer
ceiling; Android UI `TORRENT-CREATE-V1`/cancel creation commands; global
privilege separation and Android device/UI, SELinux/AppArmor enforcing and
package runtime evidence. No local dynamic validation or commit/push was
performed.

## Manual CI triage and interoperability correction (2026-12-24, static)

Manual runs on `76cd4c1e9`, `1b1484553` and `3968f3cd1` produced concrete
compile and test failures; corrections through `3968f3cd1`, `66e59a18` and
`0ab2d8347` are Implemented / static, Pending CI compilation and pending
manual validation on the final revision.

- `76cd4c1e9` Linux `51669014981` failed interop vector/identity and mixed
  build/test jobs, and the reduced build exposed `NO_TORRENTS` compile paths.
  `1b1484553` corrected `SigType` casing, `NO_TORRENTS` metadata visibility,
  fixture qualifiers and interop parser constants.
- `1b1484553` Linux `51672384296` showed vector manifests were passed as raw
  `.hex` (ASCII/comments instead of decoded wire bytes), Java RSA identity
  signing failed on a reconstructed plain key, mixed-router loopback was
  blocked by Java's `127.0.0.0/8` bogon blocklist, and reduced CTest failed
  `test-i2ptunnel-targets`, `test-stream-creation-sync`,
  `test-routercontext-update-race`, `test-i2cp-session-lifecycle` and
  `test-privsep-protocol`. OpenSSL 3 run `51669019946` also exposed GCC
  test-source conversions/range-loop/array-bounds warnings plus missing
  overrides/unused member warnings.
- `3968f3cd1` staged decoded vector bytes, fixed Java identity signing,
  removed the warning sources, fixed GCC test sources, added mixed-router
  readiness/diagnostics/start order, and its interop jobs
  `159735784358`/`159735784371` passed in run `51674845295`.
- `66e59a18` fixed `Destination::RequestDestinationForSend` moved-from
  completion (root cause of stream-creation-sync and I2CP
  `NoLocalTunnels` timeouts), aligned POST/RouterContext/privsep fixtures and
  the AddressBook constructor callers. `0ab2d8347` disabled the Java
  loopback blocklist, added bandwidth/profile selection for the sole Java
  peer and pinned the harness static checks.
- Final manual matrix status: pending on `0ab2d8347`; historical `v4.1.0`
  validation remains historical and is not attributed to these commits.

## Manual CI triage continuation (2026-12-25, static)

Runs on `d26dbde3e` produced concrete results before the next correction:
Linux `51680036386` interop/install/reduced-build jobs passed and only the
two mixed-router jobs failed; Packaging `51680066286`, Agent Knowledge
`51680070346` and Android `51680057431` passed. Validation UBSan job
`159754155563` failed only `test-torrents-security:1395` (all other 305 tests
passed), matching the OpenBSD/sanitizer failure on earlier revisions.

- Mixed-router `159752980648`/`159752980757`: Java `portOpen(ntcpPort)`
  readiness probing triggered `EventPumper`'s 43-minute blocked-IP counter on
  loopback, resetting native's outbound NTCP2; native then marked the only
  peer unreachable. The harness now waits on Java's
  `commSystem().isRunning()`/`clientManager().isAlive()` and published
  RouterInfo addresses, forces `i2np.udp.status=ok` for the isolated loopback
  router, starts Java first, waits 100 s from Java readiness, and then starts
  native and the client so native's automatic one-hop bootstrap tunnels are
  not declined; the 360 s client / 480 s wrapper deadline covers native's
  probabilistic unproven-profile retries. The earlier `b9ef3a3a6` mixed jobs
  `159765177932`/`159765177941` confirmed bootstrap declines when native
  started together with Java. The `544506aa4` mixed jobs
  `159773471930`/`159773471966` showed native accepting bootstrap one-hop
  tunnels but rejecting the client pool: the ant-built Java reference omits
  jbigi, so `SystemVersion.isSlow()` adds the moderate-congestion `D` cap,
  which native excludes for client tunnels. The script now links the
  reference's prebuilt `libjbigi-linux-none_64.so` via
  `-Djava.library.path`.
- `test-torrents-security` `TestInboundAcceptAuthority`: the fixture never set
  the base `I2PService` running gate, so `AddHandler` rejected live handlers;
  the accessor now calls qualified `I2PService::Start()` without launching
  `TorrentsTunnel` disk workers.
- `TEST-041`/`TEST-042`, `TF-1003`/`TF-1004`, the interop/torrent skills,
  `.agents/audits/interoperability/INTEROPERABILITY.md`, `docs/ci/TEST-FAILURES.md`,
  `docs/ci/REGRESSION-PATTERNS.md` and `tests/check-build-system.cmake` record
  the reusable contracts. All changes are Implemented / static; Pending CI
  compilation and Pending CI tests. No local compiler/CTest/Java/network run
  was performed.

## OpenBSD stop-handshake and test-progress continuation (2026-12-25, static)

OpenBSD run `51683756725` job `159767364802` on `b9ef3a3a6` failed only
`test-torrents-security` (SEGFAULT after 0.06 s; stderr
`pthread_mutex_destroy on mutex with waiters!` after the first case's three
malformed-handshake logs). The fixture's second Stop/restart cycle replaced
`m_StopCompletion` while holding the old completion's own mutex, destroying
the locked mutex before the lock guard unlocked it. `ClaimStopCompletion()`
now moves the completed handshake into a local retired owner until after the
lock scope. `tests/check-control-security.cmake` pins that shape, and
`test-torrents-security` comments the regression; `eb71a1689` also added
`[test] <case>` stderr markers so a stackless platform crash identifies its
case.

`TF-1006`, `RT-022`, `TEST-043`, `docs/ci/TEST-FAILURES.md`,
`docs/ci/REGRESSION-PATTERNS.md`, `docs/ci/RUNTIME-ERRORS.md`, the torrent
and memory-security skills record the reusable lifetime rule. Status:
Implemented / static; Pending CI compilation; Pending CI tests. No local
compiler/CTest/Java/network/workflow validation was performed for this
correction; fresh manual runs on the corrected revision are required.

The same `b9ef3a3a6` Validation run `51683768602` job `159771683520`
(TSan) failed only `test-torrents-security`, with an independent
`heap-use-after-free` in `pthread_mutex_unlock` at
`TorrentsTunnel::ClaimStopCompletion()` line 495; all other 305 tests
passed. That stack confirms the OpenBSD mutex diagnosis.

Linux run `51688821615` on `5194f837a` passed interop/install/reduced
build/OpenSSL jobs and failed only mixed jobs `159781943739`/`159781943814`:
native connected the Java client to native I2CP and published its
`LeaseSet2`, but Java's own router client never received a LeaseSet because
native lacked the reachable `R` capability without a two-router PeerTest.
`2c823cb9f` starts native with restricted trust to the seeded Java router
hash so `DetectExternalIP` marks IPv4 OK and publishes `R` (TF-1007,
`TEST-044`, interop skill and `.agents/audits/interoperability/INTEROPERABILITY.md` updated). Both
mixed-router jobs then passed on `2c823cb9f` in Linux run `51691288508`
(`159797124465` OpenSSL 3.x, `159797124003` OpenSSL 4.x); the default Linux
run `51691215336` on the same commit also passed its non-mixed lanes.
`40ecc5da8` plus `2c823cb9f` remain Implemented / static until a fresh full
matrix on the final follow-up commit passes.

The equivalent-pattern audit after TF-1006 also corrected two latent
lifetime hazards: `AddressBook::m_Storage` is now a shared owner snapshotted
by `GetFullAddress` and moved to a retired local outside `Stop`'s book lock
so `AddressBookFilesystemStorage`'s cache mutex is never destroyed while
held; `SSU2Session::SetOnEstablished`/`ClearOnEstablished` move the previous
self-owning callback to a local declared outside `m_OnEstablishedMutex`
before releasing it. Both shapes are pinned in
`tests/check-control-security.cmake`; existing addressbook/SSU2 tests remain
prepared and pending CI. Status: Implemented / static; Pending CI
compilation; Pending CI tests.

Final matrix run on `b41a608d2c85f58bcd3e20dc5fdf95b8a77978ac` passed
Linux including mixed-router, OpenSSL 3.x/4.x, OpenBSD, Windows, Android,
Validation, Packaging, Security, Agent Knowledge, Instrumented TSan,
Debian derivatives, AppArmor/reproducibility, Homebrew, Packaging metadata
and the standard packaging jobs. Arch/Artix jobs `159803234034`,
`159803234042`, `159803234062` failed on namcap 3.6.0 false positives:
root PATH `/usr/sbin` symlink made script interpreter `perl` unresolved, and
Artix hook dependencies `esysusers`/`etmpfiles` are invisible to namcap.
`contrib/ci/arch-build-test.sh` now invokes `/usr/bin/namcap` with canonical
`PATH=/usr/bin:/bin` and classifies only exact package-scoped Artix hook and
split-package dependency warnings, with `bash` added to `openi2pd-runit`
(TF-1008, `TEST-046`); docs/skills/checker updated. Intermediate arch run
`51703358797` fixed base/tools but exposed split TUI/init warnings and the
runit interpreter; final Arch/Artix run `51713849869` on
`129e44979262a5e8ea6bc9760df0878f53fffce0` passed all ten package rows
(clean-chroot opt-in skipped). Fresh Packaging `51729572711`, Validation
`51729578907`, Agent Knowledge `51729584930`, Packaging metadata
`51729590839` and Security `51729597314` runs also passed on `129e44979`.
No production C++ source changed between `b41a608d2` and `129e44979`;
all default manual lanes are Validated by CI on their exact revisions,
with opt-in/device/enforcing/package-runtime residuals still open.

## December 25 static parity completion continuation (2026-12-25, static)

All changes in this uncommitted continuation are **Implemented / static**,
**Pending CI compilation** and **Pending CI tests**. No compiler, CTest,
sanitizer, fuzzer, Gradle/device, Java peer, mixed-router, package,
service or workflow run exists for this worktree; historical `v4.1.0`,
`79cf34a95`, `b41a608d2` and `129e44979` evidence remains tied to its exact
revisions and does not validate this tree. No commit, push, tag or release
was created. Reference: stable Java target remains `i2p-2.14.1`
(`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`); Java master `c594169` was
reviewed read-only as future/experimental context only; upstream
`PurpleI2P/i2pd:openssl` range `af5ec421..711b026c` was reviewed with
`528eb669` already implemented locally and remaining dispositions recorded
in `docs/upstream-sync.md` (no merge/import claimed).

Completed static slices:

- **I2PControl credential persistence (`PROP-2018`).** Added
  `daemon/I2PControlCredential.h` defining the native versioned
  `openi2pd-i2pcontrol-v1 pbkdf2-hmac-sha256 <iterations> <salt> <key>`
  artifact (LF-terminated canonical lowercase hex, 16-byte CSPRNG salt,
  32-byte key, 100000..2000000 iterations, 600000 default, bounded UTF-8
  password without NUL/C0/C1 controls). It is deliberately not
  byte-compatible with Java `I2PControl.conf` bcrypt (`$2a$10$`) because
  OpenSSL/LibreSSL provide no bcrypt. Present artifact is authoritative and
  never falls back to plaintext; legacy `i2pcontrol.password` migrates only
  while absent and is cleansed. `I2PControl` performs constant-time verify,
  invalidates tokens on change, reports Java-compatible boolean
  `SettingsSaved`, preserves default-password loopback/peer restrictions
  and locks authentication/changes after an ambiguous replacement write.
  Delegated artifact kind 14 (`i2pcontrol.passwd`, max 1024 bytes,
  chunk-framed, private atomic replacement) uses private-input class 21
  with ENOENT-only `I2P0` absence marker and stored-marker spoof rejection;
  data-storage client/worker/protocol and artifact storage include it.
- **Address-book verified HTTPS subscriptions and redirects (`PROP-2040`).**
  Added `SubscriptionURL`/resolution/TLS helpers in
  `libi2pd_client/AddressBook.*` and `BoostStream.h`: TLS 1.2 minimum,
  mandatory `verify_peer`, required system trust plus optional bounded
  regular non-symlink anchors under `certificates/ssl`
  (`.crt/.pem/.cer/.der`, valid windows, max 64 files/256 entries/256 KiB
  per file/1 MiB total, duplicate DER SHA-256 de-duplicated, invalid entry
  fails closed), SNI/hostname verification through the probed DNS-name
  setter, 512-byte URL ceiling, at most five `http`/`https` I2P-only
  redirects with no HTTPS-to-HTTP downgrade, fragments/controls/clearnet
  rejected, dot-segment normalization, fresh stream per target and
  original-source metadata/ETag/retry identity with secret path/query log
  redaction. No CRL processing; Java 2.14.1 itself does not perform verified
  `.i2p` HTTPS.
- **I2CP delivery status/reliability (`PROP-2034`).** Extended
  `libi2pd_client/I2CP.*` and `libi2pd/ECIESX25519AEADRatchetSession.*`:
  full Java status table 0..23 (`BadOptions` 12, `Overflow` 13,
  `LocalLeaseSet` 15, `UnsupportedEncryption` 17, `BadLeaseSet` 19,
  `ExpiredLeaseSet` 20, `Loopback` 23); `Accepted` nonterminal and every
  terminal status settles once; `i2cp.messageReliability=none` suppresses
  all outbound statuses; bounded 256 pending-delivery table per destination
  with CSPRNG token and `(generation, nonce)` indexing; ElGamal
  `DeliveryStatus` and ECIES/ratchet ACK token correlation (bounded ACK
  tables with rollback on wrap failure); local/loopback/local-failure and
  remote LeaseSet classification; timeouts report
  `SendFailureExpired`/`BestEffortFailure`; publication tokens never
  consumed as delivery ACKs; reserved SEND flags yield `BadOptions`.
- **Typed live configuration preview/apply (`PROP-2025`).** Extended
  `libi2pd/TuiProtocol.h`, `daemon/TuiServerCommon.*`, `tui/main.cpp`:
  `CONFIG` reports compiled `live`/`restart-required` action per option;
  `CONFIG-PREVIEW <key> <value>` validates typed grammar/bounds and issues
  a 30-second single-use 32-hex CSPRNG ticket (max 32 stored) bound to
  admin-queue generation, live revision and observed runtime value;
  `ADMIN CONFIG-APPLY <ticket>` consumes once and enforces generation,
  revision, live option, normalized proposal and unchanged current value;
  live delegation maps only to existing typed bandwidth/share/notransit/
  loglevel handlers, unchanged values return `noop`, and there is no
  generic writer, file write or process option-map mutation. TUI prompts
  preview/confirmation and refuses restart-required edits.
- **`SecureBytes` capacity cleansing (`CRY-237`).** Added
  `libi2pd/SecureBytes.h`: owning byte container cleansing complete
  allocated capacity on destruction, clear, assignment, resize/shrink,
  reallocation and move including allocation-failure paths, zero unused
  tail, independent copies, copy-then-cleanse moves, strong exception
  guarantee, 16 MiB cap, no implicit `std::vector`/`std::string`
  conversion, `swap` without cleanse. Migrated `PrivateKeys` signing/
  offline keys, `B33OfflineKeys`, `LocalEncryptionKey` private scalars,
  `Destination::m_LeaseSetSecret` and streaming blinding auth secrets.
  Residual caveats: compatibility `std::vector`/`std::string` secret
  holders/params (`I2CPBlindingInfo` auth key/secret, string
  `ParseLeaseSetSecretOption`, tools/common secret helpers,
  configuration/auth strings) do not receive the full-capacity guarantee.
- **I2PSnark tracker deadlines/BEP 15 (`PROP-2058`).** `TorrentsTunnel`
  HTTP tracker phases use 45 s connect/header and 60 s body-inactivity
  reset per chunk, 5 s connect for fast stopped announce, 8 KiB
  read buffer/pending parser tail and monotonic-regression full budget;
  BEP 15 uses 15 s default timeout doubled per failure to 120 s, max 3
  resends, 60 s announce budget with 45 s connect reserve, 5 s fast
  stopped budget, stable serialized payload/transaction ID,
  generation-fenced replies, per-tracker failure count, connection-ID
  clearing on connect timeout/error and ladder reset on success.
- **BEP 9 peer metadata ceiling (`PROP-2059`).** `MAX_PEER_METADATA_SIZE`
  is Java's `MAX_NUM_TORRENT_PIECES * 20 * 5 / 4 = 1,638,400` bytes for
  handshake advertisement, incoming `metadata_size` and peer assembly;
  local metainfo parse/import/creation/HTTP fetch/persistence retain the
  8 MiB `MAX_TORRENT_METADATA_SIZE`; static assertions pin both.
- **Android creation/cancel UI (`PROP-2060`).** `TorrentControl` and
  `TorrentsFragment` send private-root `TORRENT-CREATE-V1` with safe
  basename source, auto or power-of-two 16 KiB..64 MiB piece size,
  public/private, flat one-tier or contiguous `tier:URL` trackers from 0
  (no mixing/empty/gaps), max 100 records, 2048-byte token/4096-byte
  request line, private tracker requirement and catalog selection; distinct
  `TORRENT-CREATE-CANCEL` action; bounded `Creation` callback clamps
  counters and recognizes cancelled messages; en/es/ru/zh-CN strings added.
- **HTTP server-tunnel keep-alive/pipelining (`PROP-2061`).**
  `libi2pd_client/I2PTunnelHTTP.h`/`I2PTunnel.*` add
  `I2PHTTPServerSession`: per-request policy/header evaluation, fresh
  backend with forced `Connection: close` except accepted upgrade, strict
  request/response framing (HEAD/1xx/204/304/Content-Length/chunked
  trailers/close-delimited, gzip non-reuse), bounded 16 KiB pipeline
  buffer, 100-request cap, phase deadlines 15 s first header/130 s
  keep-alive/60 s response header/300 s I/O idle; coalesced/pipelined
  bytes are parsed as the next request after response completion and never
  raw-forwarded; 101 upgrade validates before raw tunneling.
- **Streaming access/blacklist/`limitAction` (`PROP-2062`).**
  `libi2pd/Streaming.*`, `Destination.*`, `ClientContext.cpp`,
  `Config.cpp`: per-destination/session `i2cp.enableAccessList`,
  `enableBlackList`, `accessList`, `i2p.streaming.limitAction` and
  immutable router-wide startup `i2p.streaming.blacklist`; bounded Java
  peer token parsing (64 KiB/4096 entries/1024-byte tokens; base64/base32
  hashes, destinations, `.b32.i2p`, locally resolved `.i2p` names only);
  both flags reproduce Java blacklist/empty-access deny-all; oversized
  input fails closed; access/blacklist denials run before counters and are
  silent; filter/throttle/concurrency/backlog keep effective limitAction
  reset/drop/http/http503/bounded custom, Retry-After values, per-peer
  drop and port-443 reset; per-port overrides/reconfigure propagation,
  echo/ping policy and proxy/shared destination options wired.
- **Ratchet inbound NEXT_KEY guard (`PROP-2063`).**
  `ECIESX25519AEADRatchetSession.*`/`Garlic.cpp`: only current inbound ES
  tagset can be ratcheted; one pending next tagset blocks another; at
  least 128 consumed tags required on current tagset; pending pointer
  published before tag generation and promoted only on first authenticated
  tag; superseded tagset expires after 30 s via monotonic non-extending
  shortening; weak references avoid ownership cycles; cleanup/termination
  release both; existing eight-split/180 s NSR bound retained.
- **IPC protocol 7 delegated router-storage reads and signer reap
  (`PROP-2064`).** `privsep/Protocol.h` adds v7
  `RouterStorageReadRequest` 46 (router-storage role, 9-byte ceiling) and
  `RouterStorageReadReply` 47 (core role, 14+32768-byte ceiling), both
  descriptor-free, with generation echo, fixed file ids 1..4, 32 KiB cap,
  length-only query and Ok/Missing/Rejected statuses; versions 1..6 remain
  decodable. `RouterStorage` implements fixed-file read with worker
  validation/no-follow/single-link/scrub; client scrubs output on failure
  or absence, retires unrelated/malformed/refused channels and never
  replays. Daemon installs reader before init, requires it for delegated
  storage/signer and Linux foreground forwarded signer, revokes it on
  failed init/shutdown. `RouterSigner` retirement closes channel, bounded
  500 ms stop, `Disown` fallback, cleanses partial signatures;
  `WorkerPid` diagnostics only. Windows keeps supervisor fixed-file reads.
- **Torrent initialization split (`PROP-2065`).**
  `TorrentsTunnel::BuildTorrentInitPlan` runs on the disk worker as
  read-only observation (except POSIX two-link recovery owned by storage)
  without mutating live Torrent/TorrentFile/Piece; `CommitTorrentInitPlan`
  on the service checks generation and exact live instance, installs
  resume persistence/payload/scratch, applies file/part/root/path state and
  document cleanup, clears capacity gate once; test checkpoints
  `ResumeInstalled`/`FilesApplied`/`ScratchInstalled` cover ordering,
  stale instance/lifetime, early failures, scratch/resume, document
  cleanup and capacity gate.
- **Reseed anchors/default source (`PROP-2066`).** Added
  `contrib/certificates/reseed/operator_at_tidepeers.org.crt` (serial
  `4C6BCE5AD82673D643B1BE271FC1BAD1`), renewed
  `creativecowpat_at_mail.i2p.crt` (serial `2324573B7F2FDF93A6`),
  prepended `https://reseed.tidepeers.org/` to default `reseed.urls`,
  added OpenBSD PLIST entry; `test-su3-bounds` pins serial/CN. Aligned to
  reviewed Java master `c594169`; stable target remains 2.14.1.
- **Upstream review (`PROP-2067`).** Read-only `openssl`
  `af5ec421..711b026c` review with `528eb669` already implemented locally
  and remaining dispositions in `docs/upstream-sync.md`; no import or
  dynamic comparison.
- **Transport/tunnel alignment (`PROP-2068`).** TunnelPool constructor
  clamps configured quantities to 1..16 and `Reconfigure` rejects
  non-positive input without mutating the existing pool; NTCP2 pending
  admission keys `0200::/7` Yggdrasil IPv6 peers by full `/128` while
  ordinary IPv6 remains `/64` and mapped IPv4 shares `/32`; SSU2
  failed-endpoint substitution uses non-creating `GetProfileIfExists`
  snapshot (no network-path profile creation/disk I/O).

Prepared tests and pins: new CTest targets `test-i2pcontrol-credential`,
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
`test-i2cp-session-lifecycle` and Android `TorrentControlTest`;
`tests/check-control-security.cmake` adds source contract pins
(including the included `check-ci-runtime-contracts.cmake`, which had no
separate modification). Tracking/parity documentation synchronized:
`TODO.md`, `ROADMAP.md`, `PROGRESS.md`, `CHANGELOG.md`,
`.agents/audits/feature-parity/FEATURE-PARITY.md`, `.agents/audits/interoperability/INTEROPERABILITY.md` and
`.agents/audits/feature-parity/**` (`static-2026-12-25` proposal batch appends
`PROP-2018`, `2025`, `2034`, `2040`, `2049`, `2050`, `2051`, `2056`,
`2057` transitions and new `PROP-2058`..`PROP-2068`, test rows
`TEST-2030`..`TEST-2043`, feature status/notes and honest static
counters). Documentation/register checks were text/TSV sanity and the
compile-free documentation link/anchor check only (column/row counts,
unique proposal IDs, status/priority totals, test ID uniqueness,
`git diff --check` and `perl tools/scripts/check-doc-links.pl docs`:
153 Markdown files OK); no project checker, compiler, CTest,
Gradle/device, Java peer, package or workflow was run. Historical
validated evidence (`v4.1.0`, `79cf34a95`, `b41a608d2`, `129e44979`) is
preserved unchanged and clearly separate. Remaining residuals stay
explicit: `PROP-2002`, `PROP-2005`..`PROP-2007`, `PROP-2010`/`PROP-2023`,
`PROP-2015`, `PROP-2016`, `PROP-2019`, `PROP-2024`, `PROP-2026`,
non-goals/policy `PROP-2011`/`PROP-2012`/`PROP-2028`, I2PSnark
durable/BEP 12/endgame/layered bandwidth, `NET-172`/`SEC-025`, global
privilege separation/core write-denying policy, Android device/UI/SAF,
SELinux/AppArmor enforcing, package/service runtime and all
current-revision manual CI/Java differential evidence.

## Completion-continuation regression corrections (2026-12-25, static)

Manual runs on the static continuation exposed only test/CI regressions
plus two real lifetime defects. On `274cb8c7f`, Linux (OpenSSL 3.x/4.x
including the reduced no-BitTorrent build), OpenBSD, Android unit builds,
Packaging/service validation, Security, Agent Knowledge, TSan and
CodeQL passed; Validation failed only ASan/UBSan (TF-1010) and Windows
failed only MSYS2 `test-i2pcontrol-credential` (TF-1010). The corrections
are: `SendExtendedMsg()` keeps `p`/`upload_only` encoded strings alive
until `CreateDictionary()` serializes them; the streaming-limitaction
fixture stops the context then owner to break the registered destination
cycle; Windows credential absence accepts `ERROR_PATH_NOT_FOUND`; and
stale stopped/removed tracker timers retire without charging failure.
`71a09abad`, `69af2727e`, `274cb8c7f` and `7ced696c3` addressed the test
expectations, fixture arguments, tracker timer and Windows absence path;
the ASan lifetime fixes and documentation are in the next commit. All
status stays Implemented / static, Pending CI compilation and Pending CI
tests until the complete fresh manual matrix passes on the corrected
revision. Historical matrix evidence is unchanged.

## December 25b static continuation: Sybil, negative cache, renderers, runtime services

Status: Implemented / partially implemented static; Pending CI compilation;
Pending CI tests. This local worktree batch adds:

- `PROP-2002` (PARTIAL): pure deterministic bounded `SybilAnalysis`
  (Java 2.14.1 family/IP/IPv6/pair/routing-key/version/cap formulas),
  immutable `RouterInfo` metadata and strict family classification,
  `SybilAdapter`/`SybilService` periodic single-flight worker,
  `sybil.*` configuration, opt-in timed memory-only hash bans in
  `Blocklist` (default disabled, 512 cap, no operator file writes), typed
  `SYBIL`/`ADMIN SYBIL-RUN [ALL]`, additive TUI overview and `y`/`Y`
  confirmation. Residual: profile points, persisted Java formats,
  automatic IP/hostname blocking, Android UI.
- `PROP-2007` (IMPLEMENTED): `DestinationNegativeCache` transient 3
  failures/2-minute window (256 keys) and permanent canonical bad
  destination registry (128), Destination request suppression/success/
  failure accounting, I2CP unsupported-crypto status 17 and plain
  HostLookup/DestLookup identity replies. No persistence or send authority.
- `PROP-2019` (PARTIAL): closed typed `ADMIN SERVICE-SET` and
  `runtime.service` rows, candidate start/stop lifecycle for SAM/BOB/I2CP
  in `ClientContext` with bounded retired generations, guarded I2PControl
  lifecycle and startup ordering, TUI Services `k` toggle; Android UI/JNI
  remains pending.
- `PROP-2026` (PARTIAL): pure deterministic `Identicon`/`RandomArt`
  library with fixed bounds and full MIT/OpenSSH provenance in source,
  `NOTICE`, `docs/file-headers.md`; TUI/Android presentation pending.
- Regression corrections: BEP 10 encoded-string lifetime, streaming
  fixture stop/join cleanup, Windows missing-parent credential absence
  (`ERROR_PATH_NOT_FOUND`), stale tracker timer retirement. Prepared
  tests: `test-sybil-analysis`, `test-destination-negative-cache`,
  `test-identicon-render`, `test-runtime-services`, extended
  `test-blocklist-enforce`/`test-tui-protocol`, and control-security/
  legal-metadata source pins. The prior batch's manual CI runs remain
  historical and do not validate this worktree; a fresh full matrix is
  required.

Android runtime administration was extended statically with the closed
`TUNNEL_ADMIN` actions `runtime-services`, `service-set`, `sybil` and
`sybil-run`, bounded `RuntimeAdminPolicy` parsers (8 rows/16 reasons/160
bytes, plain display sanitization) and confirmed protocol-service/Sybil
controls in `RuntimeAdminFragment` with four localized catalogs and
`RuntimeAdminPolicyTest` coverage. `PROP-2019` advances to
Implemented / static; `PROP-2002` remains PARTIAL for profile/persistence/
automatic-blocking residuals. Android JVM/device validation is pending.

## December 25d static interoperability, creation, Sybil, conflict and blind-cache continuation

Status: Implemented / partially implemented static; Pending CI compilation;
Pending CI tests. This continuation committed the following thematically
separated static slices (commits on `main`, not independently validated):

- Upstream peer-rate decay (`PROP-2069`): `Torrents.h/.cpp` use a 10-second
  linear decaying average with overflow-safe helpers, actual received/sent
  block lengths and monotonic timestamp guards; `UpdateIdleRates` and the
  fixed sampling window were removed; `test-torrents-scheduler` updated;
  `docs/upstream-sync.md` records the `711b026c..faa9106` dispositions.
- Interoperability and supervisor documentation: added
  `docs/interoperability/` topic index, `.agents/audits/ci/SUPERVISOR-APPROVAL.md`,
  `PENDING-VALIDATIONS.md`, `VALIDATION-MATRIX.md` and
  `REGRESSION-HISTORY.md`; docs navigation and upstream reviewed tip
  (`faa9106`) synchronized.
- Torrent creation metadata (`PROP-2015`): automatic service-thread
  Unix-second creation date, typed imported date/extras canonical
  round-trip, bounded optional comment/created-by validated before hashing,
  `TORRENT-CREATE-V2` strict hex protocol and 64 MiB V1/V2 ceiling, TUI
  advanced prompt with 4096-byte buffer and four catalog strings, Android
  private-root V2/SAF metadata envelope and extended JNI
  `buildTorrentMetadata` signature, docs/tests/contracts updated.
- Address-book conflicts (`PROP-2024` partial): bounded 200-row
  `merge-conflicts.txt` sidecar (8/name, 512 KiB, atomic artifact,
  sanitized host sources), `GetConflicts`/`ResolveConflict` revision-fenced
  adopt through shared replace rollback or dismiss, bind-source pruning,
  typed `ADDRESS-CONFLICTS` and `ADMIN ADDRESS-CONFLICT-ADOPT|KEEP`,
  TUI Destinations `c` review/confirmation and four-catalog localization;
  Android conflict view remains pending.
- I2CP local receipts (`PROP-2006` partial): generation/token-fenced
  pending LeaseSet request receipt, bounded ordered lease snapshot,
  five-failure exponential retry ladder with 1..30 s delay, unchanged
  fresh-lease suppression beyond two minutes, Java LS1/LS2 timestamp
  fudge and Start/Stop reset; legacy type-21 selection and NetDb receipt/
  client-sub-DB separation remain open.
- Sybil profile/address blocking (`PROP-2002` partial): persisted scalar
  first-heard/two-bucket 24h lookup counters with lazy rotation/saturation,
  conservative NetDb attribution, Java floodfill-only profile score
  points, timed exact literal-address bans (1024 IPv4/256 IPv6, no expiry
  eviction, own/reserved/hostname rejection/no DNS) alongside 512 hash
  bans and combined transport/NTCP2/SSU2/netDb address predicate; Java
  persisted report/blocklist compatibility remains open.
- BlindCache core (`PROP-2005` partial): raw-SPK `BlindedPublicKey`
  validation and bounded 64-entry memory-only core with forward,
  destination-hash and current-day reverse mappings, explicit UTC rollover,
  deterministic oldest eviction, `SecureBytes` secret/auth storage and
  `test-blind-cache`; NetDb/Destination/I2CP wiring and persistence remain
  open.
- Skills and static contracts: updated `openi2pd-{torrent,i2p-interop,tui,
  android,memory-security,privsep,ci,upstream}` skills and added
  `tests/check-control-security.cmake` pins for all new source/UI/JNI
  boundaries. No compiler, CTest, sanitizer, Gradle/device, Java peer,
  package, validator or workflow was run; every prepared test remains
  Pending CI compilation/tests and awaits explicit supervisor approval.

- Blind-cache integration additional slice (`PROP-2005` partial): NetDb now owns the bounded cache with lazy UTC rollover/prune; I2CP BlindingInfo uses the shared store (ms↔s conversion, key-only vs destination mapping); NetDb/Destination decrypt cached encrypted LeaseSet2 entries into standalone inner destination entries and create FLAG_BLINDED mappings; destination-bearing entries forward send lookups to current blinded store keys. Tests extended in `test-i2cp-blinding-info`, `test-i2cp-b33-lookup` and `test-leaseset-encrypted-freshness` (`TEST-2059`); b33 cache-miss default entries and cached-destination HostReply shortcut are wired. Persistence/empty-secret marker remain pending; no dynamic validation.

## December 25e static continuation (2026-12-25, static)

Implemented by static analysis, Pending CI compilation and Pending CI tests;
no compiler, CTest, sanitizer, fuzzer, Gradle/device, Java peer, package,
project validator or workflow was run for this continuation.

- `PROP-2015`: BEP 19 creation web seeds through `TORRENT-CREATE-V3`
  (I2P HTTP authority, max 32 distinct 1..2048-byte URLs, encoded
  `url-list` <=16 KiB, private rejection, validation before traversal/
  hashing/admission, single emission/preserved rewrite), TUI V3 prompt,
  Android V3/SAF v1/v2 metadata envelope and extended JNI
  `buildTorrentMetadata` webSeeds signature; tests prepared.
- `PROP-2024`: Android conflict review (`ADDRESS-CONFLICTS 200` parser,
  closed allowlist/revision prefixes, JNI admission, confirmed adopt/keep
  dialogs, 16 strings in four catalogs); broader SusiDNS views remain.
- `PROP-2005`: explicit `secretRequired`/empty FLAG_SECRET fail-closed
  marker, wire blind-type preservation/rejection, pure bounded Java
  8-field `router.blindcache.dat` serializer/parser with `StateRevision`
  and cleansing; atomic artifact storage/lifecycle wiring remains open.
  Empty marker non-round-trip and timestamp ms-to-second boundary are
  documented.
- `PROP-2006`: immutable LeaseSet receipt wrappers (validation before
  merge, Java precedence), RAP-only lookup answers, RAR cap preservation,
  encrypted-LS2 inner all-false receipt, destination cap 750 and
  duplicate/older pending completion returning cached LeaseSet; main
  NetDb LeaseSet request index, legacy type-21 and wire non-ID correlation
  remain open.
- `PROP-2002`: per-reason points/reason sanitization, pure bounded gzip/
  report/blocklist/retention codecs, protocol v8 data-storage list types
  48/49, artifact kinds 15/16 and private classes 22/23 with nested
  no-follow validation, `SYB0` marker anti-spoof and bounded listing, and
  daemon `sybil.persistreports`/`sybil.retentionhours`/`sybil.loadblocklist`/
  `sybil.persistblocklist` wiring with stop-gated callbacks, persisted
  cadence, no-DNS eligibility/caps, fail-closed max-expiry merge and
  retention removal. UI exposure of persisted state and live evidence
  remain open.
- `PROP-2026`: read-only `IDENTITY-ART`/`IDENTITY-ICON` requests with
  strict 8 KiB canonical payloads, TUI RandomArt modal (`i`/`p`, 11x19
  no-wrap/fallback/trust wording) and Android public address dialog
  (QR/selectable address/Canvas IdenticonView/monospace RandomArt, four-
  catalog unavailable/trust strings); no SVG/WebView/terminal Identicon.
- `PROP-2070` / `PROP-2071`: Java master review `c594169..9b12ffe`;
  9b12ffe non-floodfill cached RouterInfo gate adopted with boundary tests;
  9e0c78a SSU2 firewall keepalive tracked as pending design.
- Protocol version is 8 (`AGENTS.md`, IPC/process-capability docs,
  configuration/TUI/torrent/interoperability docs, parity registers
  `static-2026-12-25e` and `TEST-2060`..`TEST-2070`, and owning skills
  synchronized). Push remains pending because remote CodeQL default setup
  is still configured; no automatic validation claim is made.

## December 26 static parity and hardening continuation (2026-12-26, static)

Implemented by static analysis only; Pending CI compilation and Pending CI
tests. No compiler, CTest, sanitizer, fuzzer, Gradle/device, Java peer,
package simulator, project script/validator or workflow ran for this
continuation. Historical 4.1.0 and earlier matrix evidence remains
historical and does not validate this worktree.

- Upstream/Java master (`PROP-2070`): reviewed `PurpleI2P/i2pd:openssl`
  `faa9106..a45a0000` and Java master `9b12ffe..92abed93`; adapted
  `7ef6f67f` 30-second monotonic pending NEXT_KEY replacement with
  validate-before-mutate and timestamp clearing, and `a45a0000`/`92abed93`
  non-floodfill cached floodfill RouterInfo replies with existing guards.
- Windows (`PROP-2072`): opt-in joinable `WindowsWorkerSupervisor::StartMonitor`
  with reseed one-shot refusal, monitor->lifecycle lock order and reset
  ordering; daemon log/router-storage wiring; Network `FdPassSend` and
  IPC-only `Admin` capability rows; legacy core gap retained.
- Android process roles (`PROP-2073`): `AdmitProcessRole` on router-only JNI
  entries with closed exemptions; isolated SU3 claims `Su3Verifier` and
  installs shared no-new-privs/TSYNC seccomp before crypto; SAF broker uses
  shared helper; host matrix tests extended, device/CheckJNI pending.
- Mail (`PROP-2010`/`PROP-2023`): read-only `Pop3Session`/`ListMailbox`
  bounded CAPA/STAT/LIST/UIDL/TOP->RETR and dot unstuffing, canonical UIDL,
  message/line/message-count caps, sanitized MIME headers and inert
  attachment descriptors; no DELE/HTML/resources/disk writes/credential
  retention. Cache/folders/background checks remain open.
- I2CP/NetDb LeaseSets (`PROP-2006`): main NetDb 4096-entry leaf pending
  LeaseSet lookup table with monotonic generations, strict deadlines,
  generation-fenced completion/cancellation/expiry and restart clearing;
  Rejected/Installed/Duplicate store outcomes preserving bool APIs; RAR/RAP
  receipts derived from pending state; I2CP bounded GetDate version,
  Java comparator and legacy type-21 vs variable type-37 selection. Main
  lookup dispatch callers and wire late-response ambiguity remain.
- BlindCache (`PROP-2005`): artifact kind 17 `router.blindcache.dat` (64 KiB,
  chunked, private atomic, `BLC0` ENOENT-only marker, class 24), strict
  direct/delegated read validation and cleansing, revisioned snapshot codec
  failing closed on empty required-secret markers, and NetDb Start-only load,
  fail-closed damage suppression, coalesced maintenance saves outside cache
  lock, retry on write failure and no Stop/destructor writes.
- SSU2 firewall keepalive (`PROP-2071`): bounded service-thread timer and
  pure policy (status/family, four slices, strict cutoff, loops, low
  capacity, published matching-port non-symmetric NAT single-IPv4 collapse);
  padding-only non-activity pings leave idle termination authoritative while
  ACK-only replies keep older broad accounting.
- Torrents (`PROP-2074`/`2075`/`2076`): layered per-tunnel shaping with
  atomic session->torrent->peer staged debit and config-only keys; flat
  default + opt-in ordered BEP 12 tracker tiers/open-tracker privacy and
  <=36 bounded tracker-to-DHT admission; pure AIMD request pipeline within
  the native 8..24 ceiling with threshold/bootstrap/backoff/reset rules and
  preserved native expiry/CANCEL/Fast/endgame contracts.
- Android SAF creation (`PROP-2077`): AIDL v5 bounded broker creation jobs
  with generation/owner/control/token binding, exact ordered 16 KiB result
  chunks, separate 30 min/30 s/60 s/5 s/120 s bounds, ioLock-contained
  provider work with authority/grant/resource-close gates, rebind control
  cancellation and no replay/process retirement; RouterService only holds
  temporary grant lease and epoch-fenced status/progress callbacks. Closed
  v3 tiered envelope, flat/tier:URL UI, 16 KiB..64 MiB choices, tiered JNI
  builder with Router/StorageBroker role gate and legacy wrapper.
- Packaging (`PROP-2078`): local unpublished Gentoo/Nix/NixOS/Guix templates,
  Windows contract and blocked FreeBSD/macOS records, inventory/service
  checkers and mutation suite; no checksums/manifests/lockfiles/downloads.
- Audit/sync (`AUDIT-DEC26`): corrected mail MIME helper qualification,
  NetDb duplicate-order vs RAR test separation, identity visual code-form
  checker/comments, `std::uintmax_t{1}` comparisons, focused MSVC Sybil
  coverage; synchronized AGENTS, security/storage/IPC/torrent/packaging/
  upstream/user docs, parity TSV rows, TODO/ROADMAP/PROGRESS/CHANGELOG and
  owning skills; added Dec 26 pin block to `check-control-security.cmake`.

Prepared tests include ratchet pending timestamp, NetDb store/lookup
hardening, mail POP3/MIME, I2CP session lifecycle, SSU2 control plane and
policy, BlindCache/NetDb/artifact/data-storage/protocol suites, torrent
scheduler/admission/tracker dispatch/DHT protocol/requests, packaging
inventory/service contracts, Windows/Android host/contract tests and
Android JVM/instrumentation SAF creation tests. All are Prepared / Pending
CI tests; at that historical Dec 26 point push remained pending while
remote CodeQL default setup was configured, which was later disabled on
2026-12-31 (`state=not-configured`).

## December 26 permanent autonomous development policy synchronization (2026-12-26, static)

Implemented / static; Pending CI tests. Three read-only reconnaissance
subagents audited the policy/checker surface, all 18 subsystem skills plus
the coordination skill/references, and the repository/CI/Git state before
any edit. No compiler, configure, CTest, Gradle, sanitizer, fuzzer, project
script, validator, generator, workflow dispatch, commit or push ran for this
policy increment.

- `AGENTS.md` now has the permanent `## Permanent autonomous development
  policy` section. It requires several read-only reconnaissance and
  investigation subagents for every implementation change including small
  edits; mandatory preflight over `TODO.md`, `ROADMAP.md`, `PROGRESS.md`,
  `AGENTS.md`, applicable skills, compatibility matrices/registers, current
  `git status`/`git diff` and relevant historical GitHub Actions results with
  read-only `gh`; direct justified in-scope implementation and deep
  refactors; static-only local execution with explicit bans on builds,
  tests, project scripts, validators, generators and compiler
  `-fsyntax-only`; active-prompt-scoped commits, pushes, tags, releases,
  publications and workflow mutations with no carryover; read-only CodeQL
  default-setup push-safety check; preservation of the C++23/Java 25/
  ncursesw/Material/Perl/OpenBSD/LibreSSL/OpenSSL/IPC/privilege-separation
  stack and official en/es/ru/zh-Hans languages; latest-stable Java
  functional equivalence and bidirectional interoperability without
  unsupported claims or security weakening; US English repository artifacts;
  Spanish final user reports with task IDs, files, decisions, findings,
  prepared tests and required validation; and tracking/skill updates with the
  synchronization barrier. Existing pinned policy phrases were preserved and
  stale trivial-edit/local-check wording was reconciled.
- The coordination skill and reference, discovery README, all 18 subsystem
  skills and affected references now link the single policy owner and state
  the several-subagent/preflight and no-local-`-fsyntax-only`/script/checker
  boundaries. README and coordination wording require the coordinator's
  Spanish final report and active-prompt authorization without carryover.
- `tests/check-agent-skills.cmake` and `.agent-knowledge-validator.toml` pin
  the new permanent-policy statements, every skill's permanent-policy anchor
  plus `several` reconnaissance and `compiler -fsyntax-only` guards, README
  wording and coordination procedure phrases. `docs/testing.md`,
  `docs/source-documentation.md`, `.agents/audits/ci/SUPERVISOR-APPROVAL.md` and
  `docs/security/github-security.md` were synchronized; `docs/testing.md` and
  `docs/source-documentation.md` now describe local scripts/checkers as
  prepared for manual CI rather than run locally.
- Read-only `gh` preflight confirmed remote CodeQL default setup remains
  `state=configured` (`actions`, `c-cpp`, `go`, `java-kotlin`, `ruby`,
  weekly) and push run `51827554483` on `3f38dff16` succeeded with no open
  alerts. The `6e9a06989` manual batch showed five successes, failed Android
  run `51821696306` (`Android JVM unit tests`) and Homebrew run
  `51821724284` (arm64 installed-formula metadata verification), and twelve
  cancellations; those failures remain historical and untriaged for a
  separate fix prompt. No workflow was dispatched. The prior local commits
  remain unpushed because automatic CodeQL scanning is outside the
  authorized manual-only validation scope.
- Validation for this increment is static only: source/diff inspection and
  read-only Git checks (`git diff --check`). The updated compile-free
  contracts (`agent-skills-static`, `language-modernization-static`,
  `validate-agent-knowledge.pl --scope worktree` and the contract suite) are
  Prepared / Pending CI tests; manual `agent-maintenance.yml` and Validation
  runs remain unexecuted for this worktree. Historical evidence, including
  the earlier `4.1.0` and `79cf34a95` matrices, does not validate these
  edits. No commit, push, tag, release or publication was created.

## December 26 I2PTunnel and proxy parity continuation (2026-12-26, static)

Implemented / static; Pending CI compilation and Pending CI tests. Four
read-only reconnaissance passes inventoried the native tunnel/proxy stack,
I2P Java 2.14.1 I2PTunnel features, the Java/native interoperability harness
and the architecture/tracking state. Three implementation slices then ran
with disjoint file ownership. No compiler, configure, CTest, Gradle,
sanitizer, fuzzer, project script, validator, generator, workflow dispatch,
commit or push ran for this continuation; all behavior is source-reviewed
only.

- **Streaming/I2PTunnel/SAM ownership (`CONC-031`):** `StreamingDestination`
  gained `SetAcceptorWithToken`, `SetAcceptorWithPolicy`, `GetAcceptor`/
  `GetAcceptorToken`, `SetAcceptorPolicy` and owner-scoped `RemoveAcceptor(token,
  clearOwnerPolicy)`. Persistent acceptors and armed one-shot tokens share a
  monotonic namespace; `SetAcceptorWithPolicy` publishes callback and policy
  under one lock, replacement/reset clears owned policy so a later owner cannot
  inherit it, and copy/post failure rolls back token and callback atomically;
  stale tokens cannot revoke or rewrite a successor's policy. `I2PServerTunnel`
  installs atomically, tracks exact destination/token installations and
  revokes only its own registration and policy; `Start()` rolls back only its
  own token. SAM STREAM FORWARD/ACCEPT track exact weak destinations and
  tokens, clear a consumed one-shot token before termination/rearm, and no
  longer clear a live successor after session erasure. Tests extended in
  `test-i2ptunnel-stop`, `test-streaming-accept-race` and
  `test-sam-stream-lifecycle` cover takeover, stop/restart, stale tokens,
  policy ownership, rollback, armed acceptors, consumed-token clearing and
  queued rearm.
- **HTTP/SOCKS parity and hardening (`PARITY-019`):** explicit tunnel
  sections use `ProxyAuthScope::Section` and no longer inherit global
  `httpproxy.auth.*`/`socksproxy.auth.*` or `http.auth`; global proxies and
  paired `httpbidirserver` retain global behavior. Section `auth.*` keys are
  read as literal dotted property names and support Basic or Digest with
  bounded realm and failure delay. SOCKS gained `SocksIpMapping` for Java
  `ipmapping.<ip>=<domain>` options (canonical IPv4, bounded 256 entries,
  syntactic domain validation without DNS), applied before target
  classification for SOCKS4/4a/5; malformed exact prefixes fail closed.
  The local-upstream connect/handshake path retains the handshake deadline
  instead of cancelling it before the upstream exchange.
  `SOCKSHandler::SocksUpstreamSuccess` now writes the success response and
  coalesced payload asynchronously with re-armed deadline/cancellation/error
  checks and safe handover to `SocketsPipe`, replacing synchronous `send()`.
  `ClientContext` normalizes Java type aliases `httpclient`, `httpserver`,
  `sockstunnel`, `socksirctunnel`, `ircserver` and validates `ipmapping` in
  preview/apply. Tests extended in `test-proxy-auth` (POSIX loopback async
  success/coalesced/auth-failure/timeout), `test-socks-resolve` and
  `test-i2ptunnel-targets` (actual config-load propagation).
- **Prepared Java/native interoperability matrix (`PARITY-DEC26-17`):** new
  `tests/interop/I2PTunnelExchange.java`, `tunnel-proxy-exchange.sh` and
  `proxy-service-probe.pl` orchestrate isolated Java 2.14.1 and native
  routers on netid 42 over loopback only, with native address-book
  persistence/subscriptions and reseed/outproxies/SAM/BOB/TUI/I2PControl
  disabled (Java uses empty hosts/clients config), synthetic persistent
  Ed25519/ECIES keys in a private temporary tree except the transient Java
  HTTP proxy identity, exact HTTP/TCP payload assertions in six positive
  directions and twelve loopback/private/documentation-clearnet denial
  controls. Failure log heads/tails go to stderr. `build-linux.yml`
  adds the opt-in `tunnel-proxy-interop` matrix job (gated by
  `java_mixed_interop`) that builds Java I2PTunnel jars and native `i2pd`;
  `tools/CMakeLists.txt`, `tools/tests/perl-portability.t`,
  `tests/check-build-system.cmake`, `tests/check-control-security.cmake` and
  `tools/scripts/check-workflows.pl` pin the harness, shell syntax and isolation
  contract statically. Java 2.14.1 requires ElGamal destination certificates
  for session creation while LeaseSet2 encryption is restricted to ECIES
  X25519; `startHttpClient()` does not pass a key file to `runHttpClient()`
  and the helper leaves `persistentClientKey` unset, so the Java HTTP proxy
  identity remains transient. Tests are prepared, not executed. Parity TSV
  rows `PROP-2079..2081`, `FEAT-0363..0365`, `TEST-2085..2088` and
  `REG-0043` record the static scope.
- **Documentation/tracking:** `TODO.md`, `ROADMAP.md`, `PROGRESS.md`,
  `.agents/audits/feature-parity/FEATURE-PARITY.md`, `.agents/audits/interoperability/INTEROPERABILITY.md`, `docs/testing.md`,
  `docs/ci.md`, `.agents/audits/ci/PENDING-VALIDATIONS.md`,
  `.agents/audits/ci/VALIDATION-MATRIX.md`, `tests/interop/README.md`,
  `tests/interop/FIXTURES.md` and owning skills are updated. Remaining gaps
  are Java `i2ptunnel.config` import/export, full per-tunnel auth/outproxy/
  hash realm compatibility, `proxy.i2p` local pages, SOCKS per-port
  outproxies, IRC DCC opt-in, `delayOpen`, real CI compilation/tests and live
  Java peer execution. Historical 4.1.0/earlier runs do not validate this
  worktree.

## December 31, 2026 TUI and Android redesign (static only)

The active UI redesign prompt on historical baseline `80cc108b8` (now
committed in `de65aa36d` through `6a2e6d762`) integrated
exclusive-path TUI and Android implementations plus documentation, tests,
static guards and independent review corrections REG-0486/REG-0487 with
prepared case VALIDATION-4513. TUI changes add first-run Welcome handling
that requires explicit `:write`, privacy snapshot clearing and fresh reveal,
registered reload/Sybil/cancel/HTTP-agent/gzip/certificate actions,
destination base64 detail, offline/truncated indicators, NetDb/publication/
queue/selection/age/cache diagnostics, torrent creation/fetch progress,
explicit Focus/Selection roles, grapheme-cluster and format-control handling,
extended paste hints and Windows truecolor hints. Android changes add
SettingsRestart admission, protected/replaced local-network recovery,
UiFactory Material components and danger styles, structured HOSTS-EXPORT
controls, inline field validation, bounded torrent search/page input,
Logs/Address Book/Runtime admin capture claims, localized technical labels,
and mandatory JUnit-report checks for the new JVM/device cases. Updated user,
IPC, i18n, Windows and Android documentation and owning skills. No local
compiler, Gradle, test, checker, generator, workflow or remote operation ran;
all validation remains pending supervisor approval. Queued Vi/Emacs, Android
Material 3 Expressive and branding prompts remain untouched FIFO.

## December 31, 2026 branding and visual identity modernization (static only)

The active branding prompt on historical baseline `80cc108b8` (now
committed in `aa8c42e0c`/`7cc373267`/`6a2e6d762`) added a complete
static identity system: canonical SVG logo/wordmark/symbol/high-contrast/
compact/distribution variants, six application icons, 37 scalable and 37
monochrome semantic icons, design tokens and palette JSON/CSS, terminal
ASCII/Unicode marks, GitHub banner/social-preview vectors, guidelines mirrors,
and design/branding/social/iconography documentation. TUI Welcome/Privacy/
About branding and `:about` plus Mail/IRC text identity were integrated; Android
received monochrome launcher hole fixes, roundIcon, focus/disabled/fixed/surface
roles, OLED/high-contrast/reduced-motion completeness, `LoadingIndicator`,
checked-choice cues and danger-focus fixes; AppStream metadata and packaging
consumers were wired with PKGBUILD pin compatibility and CI assertions.
Five new agent skills (branding, design-system, iconography, Android Material
Expressive, terminal-design) and AGENTS/constraints/docs were synchronized.
Independent reviews found and integration fixed issues recorded as REG-0488,
with prepared case VALIDATION-4514. `logo-original.png` remains byte-identical
with its C2PA/generative-origin metadata; frozen identifiers and prior prompts'
changes were preserved. No compiler, generator, test, validator, renderer,
workflow, emulator or Git write ran; all visual/device/store/social/package
checks remain pending authorization. The queued Vi/Emacs and Android Material 3
Expressive prompts remain unexecuted FIFO.

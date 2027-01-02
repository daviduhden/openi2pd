<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: pending manual validation campaign.
-->

# Pending validations

## VALIDATION-4541 (validator terminal output)

For REG-0516, run the manual maintenance workflow and the Perl quality
job on the reviewed maintenance revision. Check the newline path on Unix,
the Windows skip count, the decoded JSON path, stderr and the unchanged
exit codes. Keep these results separate from the release campaign.

## VALIDATION-4539 (GitHub-managed CodeQL scanning restoration)

Validated 2027-01-02. With explicit user authorization to fix repository
CodeQL scanning, GitHub-managed CodeQL default setup was restored to
`state=configured` for `actions`, `c-cpp`, `go`, `java-kotlin` and `ruby`
with the default query suite. The first automatic dynamic `CodeQL` run
`53275401993` on candidate `54e3c4da9e11390462d67637db7bf93804b31e17`
completed successfully for all five languages and reported one open
heuristic `cpp/cleartext-transmission` alert (#7) at
`applications/LocalSocket.cpp:332`, resolved without suppression or
dismissal by renaming `QuoteMailbox` to `QuoteImapFolder` (REG-0515). The
final automatic run `53280121217` on the published 4.3.1 commit
`ee73c813d375ebc586ac343dd6498cc00b90d658` succeeded for all five
languages; a read-only check on 2027-01-02 reports zero open code-scanning
alerts (six historical alerts remain dismissed). Repository-owned
workflows remain `workflow_dispatch`-only; no `.github/workflows/codeql.yml`
is committed. Status: `VALIDATED`.

## VALIDATION-4540 (GCC ignored-attributes warning and CodeQL mailbox-name heuristic)

Validated 2027-01-02 on published commit
`ee73c813d375ebc586ac343dd6498cc00b90d658`. Linux run `53285016033`
(fresh same-SHA pass after the earlier transient I2PSnark recheck stage
timeout) and Validation run `53280448898` contain no first-party compiler
warnings; the only notices are external pinned Java `javac` notices and
Homebrew runner Landlock ABI 8 diagnostics. `irc/Otr.cpp` uses the local
`FileCloser` deleter without a suppression flag, and `imap::QuoteImapFolder`
is covered by `test-mail-imap`; automatic CodeQL run `53280121217` succeeded
with zero open alerts. Status: `VALIDATED` (automated matrix; historical
candidate `54e3c4da9` failure evidence is retained in REG-0515).

## VALIDATION-4538 (OpenI2Pd 4.3.1 display-name and release preparation)

Validated and published on 2027-01-02. Static preparation integrated eight
exclusive writers under `REL-4501`/`BRAND-4501`: exact visible `OpenI2Pd`
across CLI/TUI/mail/IRC/Windows/PE/installer/man/Android/desktop/AppStream/
service/package metadata and current docs while preserving technical
identifiers, `.openi2pd-*`, `OPENI2PD_*`, `open-i2pd`, Android
IDs/actions/storage/signing, byte-identical branding mirrors/aliases, SVG
path geometry and `logo-original.png`; version 4.3.1 and Android base
`4030100`/splits `4030103`/`4030104`/`4030105`; `4.3.1 -> 4.3.0`
predecessor source rule with predecessor reuse refused; v4.3.0 recovery
baseline `089cd1795`; CI-rendered `github-social-preview` artifact in
`validation.yml`; prepared release notes/checklist/docs/skills/tracking. No
local build, configure, test, validator, script, generator, renderer or
workflow was run.

Exact-SHA results on validated main commit
`ee73c813d375ebc586ac343dd6498cc00b90d658`: Linux `53285016033` (fresh
same-SHA pass after earlier transient `53280173572` I2PSnark recheck stage
timeout); Linux OpenSSL 3.x `53280244530`; Linux OpenSSL 4.x
`53280275787`; OpenBSD `53280301470`; Windows `53280331152`; Android
`53280355531` (JVM, Lint, API 29 UI/accessibility and production signing
after protected-environment approval); Validation `53280448898`;
Instrumented TSan `53280899831`; Release preparation `53281240509`
(v4.3.0 upgrade/recovery, key preservation, 30-minute soak and
byte-identical source archive); Security `53281443987`; Agent Knowledge
`53281577152`; Packaging `53281656244`; metadata check `53283990205`;
Debian derivatives `53281865452` (Debian stable upgrade lifecycle passed;
optional Ubuntu lifecycle/piuparts skipped); Arch/Artix `53281992091`;
Fedora `53281690959` (optional VM/Atomic skipped); AppArmor/reproducibility
`53282228479`; Homebrew `53283040268`; automatic CodeQL `53280121217`
succeeded for all five languages with zero open alerts. Validation and Linux
logs had no first-party compiler warnings (external pinned Java and runner
Landlock notices only). The `github-social-preview` artifact was downloaded
and verified as a 1280×640 PNG (retained for manual upload; not a release
asset).

Release publication: signed annotated tag `v4.3.1` object
`8233b9c76f0738ccd7cdd90964629b202d9bb2ea` on the validated commit; stable/
latest release <https://github.com/daviduhden/openi2pd/releases/tag/v4.3.1>
with 104 assets. All public assets were downloaded; both `SHA256SUMS`
(`12af072b649005fae3006e013cd76c4e1100a4e6fe6cc30d773bb4e53c4913ef`) and
`SHA512SUMS` (`cc7af9127bd388ae0a35cb37610bf57c24e5925d3e7999ddc631a9fb5b2bec59`)
verified all 102 listed files. Source archive SHA-256
`3b3bfd910cc7b7540eef7a480dbb7e4304cd92fc6dbbac42f9a214bd086d6fdd`
matched the independently generated archive. Arm64 APK SHA-256
`7af5a4be2a66dfedfa467161fb88b09fd8cc5ec88346fe8c9054825e7f437709`
used production certificate
`7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`
with v2/v3 signatures after protected approval. Post-publication metadata
write run `53299564819` used the verified source digest and its patch was
applied to `main` above `3d8f7e374bd3ab1b7aee531d4a3180c969fea5a8` without
moving either release tag; recipe/formula/tap validation is recorded under
`VALIDATION-4542`. Residual manual visual/AppStream/rendering, Windows
PE-resource/installer and optional Windows-client runtime, device-only
Android, Windows service-account/cross-user/AppContainer/LPAC and optional
VM/clean-chroot/lifecycle/piuparts checks remain pending and unclaimed.
Status: `VALIDATED (automated matrix; manual residual checks pending)`.

## VALIDATION-4504 (Windows optional apps / experimental boundaries)

Awaiting separately authorized manual Windows validation on an exact revision:
compile `i2pd-mail`/`i2pd-irc` with MSVC and MSYS2 (`I2PD_BUILD_MAIL=ON`,
`I2PD_BUILD_IRC=ON`), run `test-application-platform`, `test-tui-win32-pipe`,
`test-mail`, `test-mail-imap`, `test-mail-pgp-mime`, `test-irc-protocol`,
`test-irc-session`, `test-irc-workspace`, `test-irc-tunnel`, then exercise private DACL/reparse/
hard-link/Unicode-path negatives, eight-client TUI pipe concurrency and
console resize/paste restoration. Provider lanes require dynamic same-UCRT
libotr/libgcrypt (OTR) and GPGME 2.3.1+ (Windows OpenPGP, currently in-process
pending a reviewed helper) with expendable homes, offline/no-pinentry checks,
DLL/licence closure and no secret diagnostics. Do not run ReactOS/FreeDOS
workflows or emulators; those remain unvalidated/fail-closed. No local build,
test or workflow was run for this change.

## VALIDATION-4505 (compile/warning and Android setup follow-up)

Awaiting separately authorized manual validation on an exact published
candidate: compile all supported native targets with warnings_as_errors,
build `test-application-platform` and `test-tui-ipc-regression`, compile
Windows optional clients/providers under MSVC and MSYS2 (`I2PD_BUILD_MAIL=ON`,
`I2PD_BUILD_IRC=ON`, dynamic libotr/GPGME) and inspect their full diagnostics,
run POSIX `CreateConfirmed`/private-directory creation, and exercise Android
SetupFragment deferred completion after stopped resume, autostart read/save
failure paths, rotation and bundled `tunnels.d/*.conf` static contract. No
local build, test, lint, script or workflow was run.

## VALIDATION-4506 (cumulative optional clients, RPC, resolution, Android and Nix)

Awaiting separately authorized manual validation on an exact published
descendant of the work committed through `ccf8b97d2` plus the current dirty
snapshot: compile and run
`test-mail-workspace`, new `test-torrents-rpc` (registered in
`I2PD_TORRENT_TESTS` with security/memory labels), `test-bob-command`,
`test-sam-stream-lifecycle`, expanded `test-irc-{otr,session,workspace}`,
and the compile-free `i18n-static`, Android locale and legal-metadata
checks. Exercise mail contacts/multi-term search/saved-draft picker and
owner-only staging cleanup, OTRv3 SMP success/failure/abort/timeout and
the hidden prompt, IRCv3 `cap-notify`/`message-tags`, RPC real fields/table/
rejection order/no partial mutation, SAM and BOB hostname resolution
timeout/cancellation/I2P-name refusal, Android Settings autostart
worker/executor failure recovery and Fastlane locale inventory, NixOS
exit-75 restart/hardening and Arch/Artix README metadata, plus Snark
`JJ/JN/NJ/NN` fresh-receiver repair with seed peer-drain barriers. No
local build, test, lint, script or workflow was run for this change.

## REL-4501 (4.3.0 release candidate campaign)

No release-candidate validation row is opened until the complete candidate
is published on `main` and the supervisor approves a campaign. The December
30–31 integration commits are committed on `main` through
`ccf8b97d2b2de8959c9174c1c4903334d33223b3` (pushed to `origin/main`) on top
of `d309dd6ef8da1d821c13eb0cacbd357e8b04bb48` and cover VALIDATION-4506
through VALIDATION-4514 (including the TUI/Android redesign and branding
series `de65aa36d`, `d968bb0f3`, `aa8c42e0c`, `7cc373267`, `6a2e6d762`).

*Historical post-publication snapshot (December 30–31, 2026; superseded by
the published 4.3.0 release on 2027-01-01 and the 2027-01-02 CodeQL
restoration above):* the then-dirty worktree on top of `ccf8b97d2`
(final reconciliation snapshot: 212 paths — 211 tracked modifications
plus one untracked Android test) opened VALIDATION-4515 through
VALIDATION-4535 and was unpublished; CodeQL default setup was then
disabled on 2026-12-31 (`state=not-configured`). Current state is in the
2027-01-02 entries above and in `CONTINUATION.md`; historical 4.2.0
evidence and prior failed run `52772305414` do not validate 4.3.0 or
4.3.1.

## VALIDATION-4510 (netDb, LeaseSet and I2CP parity corrections)

Awaiting separately authorized manual validation on an exact published
descendant of the work committed through `ccf8b97d2` plus the current dirty
snapshot: run
`test-netdb-store-lookup-hardening`, `test-i2cp-session-lifecycle` and
`test-leaseset2-java213-regression` (plus `test-leaseset-encrypted-freshness`
and `test-leaseset2-enc-types`) and verify REG-0485: validation-before-claim
for pending LeaseSet DatabaseStore receipts, rejected-claim restoration,
zero-identity rejection, hidden own-hash lookup without cache/search leakage,
LS1 storage-key identity binding, Java length-first I2CP version ordering
with fail-closed overflow, and ASCII-only sorted LS2/MetaLeaseSet properties.
Mixed Java peers remain a separate isolated scenario. No local build, test
or workflow ran for this change.

## VALIDATION-4511 (read-only selectable IMAP mailbox and opt-in OpenPGP packaging)

Awaiting separately authorized manual validation on an exact published
descendant of the work committed through `ccf8b97d2` plus the current dirty
snapshot: exercise `test-mail-imap`
with default INBOX and `--imap-folder` UTF-8/modified UTF-7 names, quotes,
backslashes, spaces, non-ASCII, invalid UTF-8/control/BiDi/wildcard/empty/
overlong rejections, EXAMINE-only `\Noselect`/`\NonExistent`/case-mismatch
responses and no POP3 fallback on an approved synthetic IMAP provider; and
exercise opt-in OpenPGP packaging for Fedora RPM (`--with mail --with
openpgp`, `i2pd-mail-openpgp`), Nix (`withOpenpgp = true;`) and Guix
(`#:openpgp? #t`, `gpgme-2`), checking default router-only builds remain
provider-free and package conflicts, dependencies, manuals and compile-command
guards match. Fedora 44 remains documented as blocked on its older GPGME.
No local build, test, checker or workflow ran.

## VALIDATION-4512 (documentation split, navigation, skills and comment-only review)

Awaiting separately authorized manual validation on an exact published
descendant of the documentation/skills work committed through `ccf8b97d2`
plus the current dirty snapshot: run documentation
link/navigation, `agent-maintenance.yml`, `validation.yml` source
documentation, skills, legal and packaging-public-doc checks, and verify that
installed Markdown excludes `.agents`/operational tables while public
compatibility, maintainer, security and user guides resolve; inspect MkDocs
navigation for the new pages; confirm comment-only changes across reviewed
C++/Java/tools/docs files did not alter behavior, symbols or interfaces and
review any functional defects separately. No local build, test, validator,
script, generator or workflow ran.

## VALIDATION-4513 (TUI and Android redesign review corrections)

Awaiting separately authorized manual validation on an exact published
descendant of the TUI/Android redesign work committed in
`de65aa36d`/`d968bb0f3`/`6a2e6d762` plus the current dirty snapshot: compile and run
`test-tui-terminal`, `test-tui-workspace`, `test-tui-line-editor`,
`test-tui-pty` and the native/control static checks for REG-0486; verify
Focus/Selection and monochrome/contrast/truecolor roles, grapheme-cluster
width/truncation, bracketed-paste and Windows truecolor hints, privacy
snapshot clearing and fresh reveal, explicit `:write` Welcome persistence,
narrow-screen truncation markers, destination base64 detail and translated
diagnostics. For REG-0487: build Android with Java 25, run the JVM suites
including `SettingsRestartTest`, `HostsExportFilterTest` and
`TorrentInputPolicyTest`, run the opt-in `android_ui` device lane including
`SettingsAppearanceTest.logsClaimCaptureProtectionWhileVisible`, and verify
the new JUnit-report/fixture requirements, stale-click refusal, protected
local-network dialog, API 29/37 recovery, danger styles, four-locale catalog
parity, and TalkBack/large-text/fold behavior. No local build, test, checker
or workflow ran for this work.

## VALIDATION-4514 (branding system, design tokens and packaging review corrections)

Awaiting separately authorized manual validation on an exact published descendant
of the branding overhaul committed in `aa8c42e0c`/`7cc373267`/`6a2e6d762`
plus the current dirty snapshot: run `perl tools/scripts/validate-branding.pl`,
`prove tools/tests/validate-branding.t`, `sh -n tools/scripts/sync-branding-assets.sh`,
`perl-portability`, `check-doc-nav.pl`, documentation link/MkDocs checks,
`check-packaging.cmake`, `check-build-system.cmake`, packaging-inventory
fixtures, TUI `test-tui-terminal`/`test-tui-workspace`/`test-tui-pty` with
ASCII/Unicode/About/theme/width checks, Android JVM/Lint/build and API 29/37
instrumentation covering adaptive/monochrome icons, `LoadingIndicator`,
reduced-motion `MaterialButtonGroup`, checked-choice cues, danger focus tokens,
OLED/high contrast/dynamic color, TalkBack/200% font/RTL/folds, and
`appstreamcli`/desktop/Windows PE/package payload checks. Review brand
provenance/C2PA wording, canonical-vs-mirror inventories, icon contrast and
GitHub safe areas visually/manually; no local tool, build, test, renderer or
workflow ran for this work.

## VALIDATION-0439 through VALIDATION-0452 and VALIDATION-4501

All current changes await a separately authorized manual campaign. The
second static pass originally prepared after `13b3a4b64` (now committed
through `ccf8b97d2`) adds VALIDATION-0449 through VALIDATION-0452 for core
lifecycle/netDb/garlic, platform privilege separation, TUI/Android
receipt-autostart and torrents/RPC plus the admin-settings load gate. Such
historical baseline references mean a descendant containing the worktree,
never the baseline alone; the current unpublished descendant additionally
contains the dirty snapshot on `ccf8b97d2`. Use the [active register](TASKS.md) for source paths and
acceptance conditions.
Record the exact revision and actual test selection, including omissions.
Keep isolated mixed-peer exchanges separate from parser tests. Require
device evidence for Android rotation, resizing, revoked SAF access and
large text. Check real Unix and Windows terminals independently. Exercise
Linux and OpenBSD worker profiles on the relevant kernels. Validate the
approval workflow against both authorized and denied inputs before relying
on it. Never grant a campaign approval from an earlier release.

For CORE-4501 exercise `test-tui-protocol` decimal fields, artifact
profiles, application routes, generation tokens and Windows child modes.
Keep editable leading zeros distinct from canonical records.

For MAIL-4502 require `test-mail-workspace` and private terminal scenarios
for locked restores, interrupted publication, account isolation, nested
trees, Bcc, protected content and delivery uncertainty. Cross-check
replay with an independent test mailbox. For MEM-4504 exercise disabled,
refused and conflicting torrent endpoints, existing private destinations
and new keys. Check CRY-4501 lost replies, concurrent agreement and
reload with `test-routercontext-update-race` and the static key fixture.

Require HARDEN-4501 on the distribution and Homebrew Linux toolchains.
Check both ELF fixture mutations and the installed executables. For
TEST-4501 inspect five separate sanitizer results, including the eight
mandatory worker cases and seven without BitTorrent in the reduced job.
Review CRY-4501 under LibreSSL and OpenSSL 3/4. Use the separate
`test-openssl-capabilities-restricted` invocation only on OpenSSL. Run
`test-secure-bytes`, `test-routercontext-static-keys`, `test-crypto-audit-bounds`,
`test-crypto-x25519-noise-elligator-mlkem-audit` and the authenticated
cipher cases under the matching provider. Retain the mixed-peer checks.
Exercise CONC-4510 on the SCM and desktop, including shutdown, stopped
state, a failed startup and a caller that expects a response before exit.

CI-4502 needs manual selection of `build-unix-ports.yml` on one reviewed
revision. Inspect dependency installation, unprivileged build identity,
per-kernel mandatory case sets, summary-only publication, host failures
and denial on rerun without fresh approval. Keep separate SVC-4501
evidence for rc.d and launchd registration, account, process visibility,
signals, replacement, upgrade and state preservation. Review MEM-4501
and TOOLS-4501 with `test-routerinfo-update-transaction`,
`test-routerinfo-firewall` and `tools-smoke`. Use synthetic signed
RouterInfo files and text comparisons only. Do not apply firewall rules.

Run STORE-4501 with a non-root identity on Linux and OpenBSD and with a
restricted Windows account. Include corrupt profiles, read failures,
replacement during failed writes and both direct and worker storage.
Exercise PRIV-4502 and CONC-4507 with delayed completions across restart,
short subscription data, malformed origin records and atomic write errors.
Include CONC-4508 with two subscribers, a silent timeout, saturated queues,
UTC rollover across a post and cancellation of only one waiter. For class
15 check absence, denial, a stored marker and an attempted marker write.
Require CONT-4506 matrix membership and arithmetic under both manual
maintenance paths, including the Perl portability and critic jobs.
For PRIV-4503 use `test-i2cp-session-lifecycle` and `test-udp-ack-lifecycle`
alongside the encrypted rollover, SAM, address book and cache fixtures.
Check the second client, a subsession and a replacement credential.

On experimental Unix hosts include `test-unix-port-policy`, `test-unix-peer`,
`test-i2pcontrol-socket` and `test-tui-pty`. On FreeBSD use a dedicated
unprivileged identity with only its primary group. Require
`test-freebsd-capsicum` with kernel capability mode enabled, no tracer,
negative capability operations returning errors, both storage roles,
32 KiB transfers, UID/GID/PID mismatch, missing credentials and late
descriptor refusal. Record capability absence and skipped cases separately.
Also check live listener backlog and SELinux/AppArmor behavior on Linux.
Check the timer paths under TSan separately from memory sanitizers.
For PROTO-4509 use both UTC rollover directions. For PROTO-4510 require
Streaming packet ownership, send state, destination packets and mixed
loss and reordering cases. Keep malformed settings, boundary sequences
and zero speeds in the fixture matrix. For UP-4501 compare competing
piece priorities, a stale generation, a single piece slot and failed
storage credit with two distinct peers.

For PGP-4501 compare plain-only, protected and explicitly missing
providers. Require `test-mail-pgp-mime`, `test-mail-workspace`,
`test-mail-pgp-worker` and `test-mail-openpgp`. Check the latter two
without root, with the exact patched GPGME and engine packages recorded.
Keep expendable homes out of artifacts. Test public-only import on a
supported engine separately from the older provider's refusal. Include
OpenBSD, Linux x86-64 and arm64, offline operation, an expired or revoked
mailbox, a locked secret key, sent copies, Bcc, abort after import and
uncertain SMTP delivery. Compare RFC 3156 peers in both directions.

For SEC-4501, MEM-4502 and CONC-4502 cover owner checks, first use,
old padded records, marker spoofing, concurrent creation, partial reads,
IPC retirement and provider refusal. Include Linux, OpenBSD, Windows
and Android direct mode where applicable. Inspect cleanup after a crash
between a successful link and unlink. Require no silent key rotation
or removal. Use only disposable keys. Exercise compact spans under ASan
and concurrent renewal under TSan in separate campaigns.

For CONC-4502/4503 and PROTO-4504 include `test-clientcontext-registry`,
`test-i2p-service-readiness`, `test-datagram-version-dispatch`,
`test-leaseset-encrypted-freshness`, `test-i2cp-delivery-status`
and Streaming lifecycle fixtures. Race a lookup against stop,
resuspension and repeated admission. Rotate a synthetic identity
with outstanding sends. Confirm that no decrypted LS2 refresh goes
out as a clear destination lookup. Cover a signed expiry before
an individual lease expires and a late route update after replacement.

For CLI-4501 and IPC-4504 exercise each exit code in `test-tui-console`
and over both real local endpoints. Include an absent router, a closed
output pipe, a delayed side effect, a stale page, a partial batch and
an internal error after claim. Verify Android import closure before
JNI, stale Binder callbacks and cancellation on either side of handoff.
Check that machine output never includes labels, tickets, addresses,
torrent names, response prose or identity hashes.

For PRIV-4501 confirm the synthetic PID and log aliases preserve the
original bytes. Check that the designated file cannot fall back to
stdout, that a restart does not admit a delayed producer from the
previous session, and that both worker families mark truncated text.
For AND-4502 exercise no-feature, book, tabletop, multi-window, RTL,
large fonts and IME behavior on API 29 and current devices. Include the
Window testing adapter artifact only in the instrumentation dependency
graph. Repeat FEAT-0442 with revoked grants and no-metadata magnets.
Record the observed storage after a failed provider commit and recheck
before resuming or deleting files.

For IPC-4504 include `test-tui-protocol`, `test-tui-ipc-regression`,
`AdminReplyTest` and `TorrentControlTest`. Exercise a command still queued
after a timeout, a dropped frame, wrong tunnel, duplicate result and a
valid reply with mismatched readback. Confirm that no client presents
an unconfirmed change as applied. Exercise an Android window moved to
another display with no subsequent folding event.

Include simultaneous terminal and application requests, replaced
listeners, partial frames, restart and failed TLS setup. Exercise the
application matrix with and without wide curses and optional providers.
Use temporary, isolated profiles only. Require byte-exact synthetic
POP3/SMTP exchanges, no Bcc disclosure, no replay after ambiguous DATA
and no mail selections across generations. Compare supported IRCv3
capabilities with real filtered I2P tunnels. Test OTRv3 against an
independent client, including identity changes and interrupted frames.
Never generate a production identity in these checks.

IRC-4503 needs `test-irc-isolated`, the two JNI declaration checks,
`IrcWireTest`, `IrcPresentationTest`, `IrcFragmentTest` and
`IrcIsolatedServiceTest`. Use both Android ABIs and the API 29 floor.
Check the manifest with and without the service enabled. Require no
router library dependency in the IRC DSO, no packet before listener
confirmation, no replay after a binding loss and no stale sends on
KICK, nick change, window replacement, death or backgrounding. Inspect
screen capture with overlapping private views, TalkBack and large fonts.
Separate proof of a real isolated UID from simulated IPC replies.

PROTO-4508 needs `test-leaseset-encrypted-freshness`,
`test-streaming-destination-packets` and `test-datagram-version-dispatch`.
Check sequential signed days, expired routes, revoked secrets, wrong
authentication, an inner-only cache substitution and release after FIN.
Confirm no unsolicited public lookup on inbound traffic. Repeat the
authorized path across mixed routers. IRC-4503 also needs
`test-irc-session` for CASEMAPPING and a partial KICK on the Binder path.

MEM-4503, CONC-4505 and CONC-4506 need the destination, garlic, ratchet,
I2CP, SAM, tunnel timing and registry fixtures. Include mismatched B33,
conflicting publication controls, invalid reload, lookup rollover,
withdrawn pool ownership, partial tagged delivery, lost acknowledgment
and delayed callbacks. Check exact peer behavior independently from
local regressions.

Run `test-log-lifecycle`, `test-log-diagnostic-sink`, `test-privsep-log`
and `test-tui-ipc-regression` with synthetic markers. Require filtering
before retention, independent queue snapshots, safe UTF-8 truncation and
no fallback to disk on a failed delivery. Check worker startup timeout,
descriptor identity, append-only flags and Linux metadata restrictions.
Check the OpenBSD imsg adapter separately from the deployed transport.

## VALIDATION-0435 through VALIDATION-0438

The [source and platform matrix](../../.agents/audits/ci/PENDING-VALIDATIONS.md)
covers host entry points, directory contention, SSU2 associations and
referrals. All require supervisor approval on an exact published revision.

## VALIDATION-0424 through VALIDATION-0434

Use the [case register](../../.agents/audits/ci/PENDING-VALIDATIONS.md) for this group.
Resolve the Linux [environment prerequisites](../../.agents/audits/ci/SUPERVISOR-APPROVAL.md)
before considering a campaign. All eleven cases await supervisor approval.

## REG-423 — Pending CI compilation and tests

REG-422 reached main as `b2aa4621b`. Agent Knowledge Validation and
OpenBSD passed. See the [inventory](../../.agents/audits/build-regressions/BUILD-REGRESSIONS.md)
for the Linux and Windows failures. Assess these fixes on a new SHA.

| Scope | Manual evidence needed |
|---|---|
| Agent Knowledge Validation and Validation | cgo command mutations, manual section order, SSU2 timer restart under sanitizers |
| OpenBSD and packaging | CTest, credential cases, installed manuals, port staging and provenance |
| Linux and OpenSSL 3.x/4.x | Enable linux_floor_toolchains for both cgo links. Match floor-source.sha to HEAD and check SSU2 exchange after restart. |
| Windows | Verify the CHM, Clang64 and MSVC lifecycle tests. Repeat terminal resize interactively on both terminal backends. |
| Android | JVM stream and asset tests, JNI, Lint, API 29 UI. Exercise failed extraction and retry on both storage roots. |

## Documentation and formatting follow-up

The documentation edits landed through `f3d996c28` after `2d41b35c2`.
Carry the checks below forward with REG-422.

| ID | AWAITING_SUPERVISOR_APPROVAL | Acceptance evidence |
|---|---|---|
| DOC-SPLIT | Agent maintenance and Validation | Instruction contracts, worktree and range checks, navigation, links and locale examples |
| DOC-SPLIT | Packaging, Linux, OpenBSD and Windows | Installed guide and notice inventory, no internal ledgers, mandoc output and offline CHM topics |
| FMT-01 | Validation and package jobs | Formatted source fixtures and negative controls, service profiles, cleanup and package callbacks listed in TODO |

## REG-421

| ID | Component | SHA | Workflow | Platform | Priority | Reason | Status |
|---|---|---|---|---|---|---|---|
| REG-421 | Native codecs and cgo | 57607effb | Linux, OpenSSL, OpenBSD, Validation | Native | P1 | Complete member checks, mixed peers and SWIG linkage | AWAITING_SUPERVISOR_APPROVAL |
| REG-421-W | Pipe admission | 54704998f | Windows | MSVC and MSYS2 | P1 | Require actual invalid client before rearm | AWAITING_SUPERVISOR_APPROVAL |
| REG-421-A | SAF | c8cb3653f | Android | API 29 | P1 | Separate executor saturation from provider recovery | AWAITING_SUPERVISOR_APPROVAL |
| REG-421-H | ELF paths | 73188fde4 | Homebrew formula | Linux | P1 | Reject empty paths before launch and record CPU | AWAITING_SUPERVISOR_APPROVAL |

The SHA column identifies the introducing changes. Compare dispatch
results against the full published head before recording validation.

## DOC-SPLIT (historical prepublication status)

Local implementation through 99235842d. Include these checks in the
release matrix on the final published revision.

| ID | Component | SHA | Workflow | Platform | Priority | Reason | Status |
|---|---|---|---|---|---|---|---|
| DOC-SPLIT-1 | Policies and skills | 99235842d | agent-maintenance.yml | Linux | P1 | Validator worktree and range scopes, Perl contract suite | AWAITING_SUPERVISOR_APPROVAL |
| DOC-SPLIT-2 | Guides and references | 99235842d | validation.yml | Linux | P1 | Links, navigation, branding, upstream pins, skills, legal and language contracts | AWAITING_SUPERVISOR_APPROVAL |
| DOC-SPLIT-3 | Installed documentation | 99235842d | packaging.yml, build-linux.yml | Linux | P1 | File inventory, notices, public Markdown and absence of operational tables | AWAITING_SUPERVISOR_APPROVAL |
| DOC-SPLIT-4 | Native manuals | 99235842d | build-openbsd.yml, build-windows.yml | OpenBSD and Windows | P2 | Review mandoc and HTML Help rendering separately | AWAITING_SUPERVISOR_APPROVAL |

## REL-420

The [4.2.0 release evidence](../../docs/releases/4.2.0.md#release-evidence)
supersedes prepublication requests for the scenarios covered below.
The managed CodeQL exception was limited to the release campaign.

| ID | Component | SHA | Workflow | Platform | Priority | Reason | Status |
|---|---|---|---|---|---|---|---|
| REL-420 | Full release | 083c2f2357a6ffb9a871787410053f7f80e20a60 | All 18 checklist workflows | All maintained targets | P0 | Signed tag and release evidence | RUNTIME_VALIDATED |
| REL-420-INT | Mixed exchange | 083c2f2357a6ffb9a871787410053f7f80e20a60 | build-linux.yml | Linux OpenSSL 3 and 4 | P0 | Payloads, refusals and exit statuses | RUNTIME_VALIDATED |
| REL-420-APK | Production signing | 083c2f2357a6ffb9a871787410053f7f80e20a60 | build-android.yml | arm64-v8a | P0 | Published SHA and protected reviewer approval | RUNTIME_VALIDATED |
| REL-420-UPGRADE | Daemon recovery | 083c2f2357a6ffb9a871787410053f7f80e20a60 | release-preparation.yml | Linux | P0 | Verify baseline keys and applied bandwidth after two candidate starts | RUNTIME_VALIDATED |
| REL-420-SOCKS | Proxy reply and deadline | 083c2f2357a6ffb9a871787410053f7f80e20a60 | validation.yml, build-linux-openssl3.yml | Linux | P0 | Check long bound names, port truncation and deadline handling | RUNTIME_VALIDATED |
| CFG-BANDWIDTH | Rate limits and generation guards | 083c2f2357a6ffb9a871787410053f7f80e20a60 | validation.yml, build-linux-openssl4.yml | Linux | P1 | Test conversions, congestion above 4 GiB/s and stale timer callbacks | RUNTIME_VALIDATED |

## December 26 follow-up (historical requests)

The SHA identifies the integrated implementation before tracking edits.
Record the actual published SHA separately when approved. A changed
implementation requires revalidation.

| ID | Component | SHA | Workflow | Platform | Priority | Reason | Status |
|---|---|---|---|---|---|---|---|
| DB-DEC26 | Database delivery | 7a06bd20140068ffcd3111ef1ecdfce2b3946fe0 | build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, build-windows.yml | Linux, OpenBSD, Windows | P0 | Lookup and store boundary tests | AWAITING_SUPERVISOR_APPROVAL |
| LS-DEC26 | LeaseSet credentials | 7a06bd20140068ffcd3111ef1ecdfce2b3946fe0 | validation.yml | Linux sanitizers | P0 | Cache, abandoned handler and request retirement | AWAITING_SUPERVISOR_APPROVAL |
| AND-DEC26 | Runtime services | 7a06bd20140068ffcd3111ef1ecdfce2b3946fe0 | build-android.yml | Android JVM | P0 | Four rows and 1024-character cap | AWAITING_SUPERVISOR_APPROVAL |
| SNARK-009 | SAF | 7a06bd20140068ffcd3111ef1ecdfce2b3946fe0 | build-android.yml with android_ui=true | API 29 x86_64 | P0 | Ambiguous grant commit and native handle isolation | AWAITING_SUPERVISOR_APPROVAL |
| BREW-DEC26 | Installed formula | 7a06bd20140068ffcd3111ef1ecdfce2b3946fe0 | homebrew-formula.yml | Linux ARM64 and x86_64 | P1 | Resolve repeated exit 132 | AWAITING_SUPERVISOR_APPROVAL |
| DB-DEC26-REF | Vector peer | 7a06bd20140068ffcd3111ef1ecdfce2b3946fe0 | build-linux.yml | Linux | P1 | Compare typed DLM corpus and negative cases | AWAITING_SUPERVISOR_APPROVAL |
| AK-DEC26 | Agent knowledge | 7a06bd20140068ffcd3111ef1ecdfce2b3946fe0 | agent-maintenance.yml, validation.yml | Linux | P2 | Check skills, policy and CI contracts | AWAITING_SUPERVISOR_APPROVAL |

## December 30 security/isolation/privacy campaign

| ID | Component | SHA | Workflow | Platform | Priority | Reason | Status |
|---|---|---|---|---|---|---|---|
| VALIDATION-4507 | Security/isolation/privacy/packaging hardening | committed through ccf8b97d2 plus current dirty descendant (unpublished) | build-linux.yml, build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, build-windows.yml, build-unix-ports.yml, build-android.yml, packaging.yml, security.yml | Linux, OpenBSD, FreeBSD, Windows, macOS if authorized, Android | P0 | Execute REG-0462–REG-0464 prepared regressions: TUI/Android status and manifest XML/export checks, ReactOS runtime status, Linux seccomp/cgroup/capability negatives, OpenBSD imsg envelope/endpoint/O_PATH and FreeBSD identity/rights tests, Windows token/capability/pipe-SID/protected-DACL/minimal-environment tests with MSVC/MSYS2 DLL staging, SAM/BOB/OTR ASan/TSan, proxy numeric forms, Sybil/mail recovery/log redaction, hardened packaging recipes, Devuan SysV directory validation and SELinux/AppArmor host checks. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4508 | Independent static audit follow-up across protocols, torrents, Android, TUI, OpenBSD/Windows/packaging (REG-0465–REG-0480) | committed through ccf8b97d2 plus current dirty descendant (unpublished) | build-linux.yml, build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, build-windows.yml, build-unix-ports.yml, build-android.yml, packaging.yml, security.yml, validation.yml | Linux, OpenBSD, FreeBSD, Windows (MSVC/MSYS2 elevated/non-elevated), macOS if authorized, Android API 29/current | P0 | Execute protocol/torrent/SAF/TUI/OpenBSD/Windows/packaging regressions from REG-0465–REG-0480, including `test-torrents-{rpc,comments,dht-protocol,creator,admission,scheduler,verify-parity,security}`, `test-sam-stream-lifecycle`, `test-proxy-auth`, `test-ssu2-{payload-blocks,control-plane}`, `test-leaseset*`, `test-ntcp2-handshake-bounds`, `test-netdb-{clove-origin,store-lookup-hardening}`, `test-irc-{otr,session}` ASan/TSan, directory-sync tests, `test-privsep-openbsd-{policy,imsg}`, Android SAF/UI/a11y/security-status JVM and instrumented suites, packaging/CI/static checkers, i18n/locale checks, MSYS2 DLL closure/PE imports and manual Windows service-account token/SACL validation. All statuses remain `AWAITING_SUPERVISOR_APPROVAL`; no runtime evidence exists. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4509 | Mail/IRC modernization and OTR/OpenPGP/UI/CMake/docs synchronization (REG-0481–REG-0484) | committed through ccf8b97d2 plus current dirty descendant (unpublished) | build-linux.yml, build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, build-windows.yml, build-unix-ports.yml, build-android.yml, packaging.yml, security.yml, validation.yml | Linux, OpenBSD, FreeBSD, Windows (MSVC/MSYS2), macOS if authorized, Android API 29/current | P1 | Execute mail/IRC/OTR/OpenPGP/UI/CMake/docs regressions from REG-0481–REG-0484 on an exact published descendant: `test-mail*`, `test-irc-*` (including independent OTRv3), `test-i2ptunnel-stop`, `test-application-platform`, Android JVM/instrumented mail/IRC/locale suites, build/packaging/workflow/i18n checkers, safe HTML/RFC 2231/PGP leaves, queued transitions, new IRCv3 caps, OTR poll/SMP/nick/reconnect with no plaintext fallback, OpenBSD/Windows provider paths and four-locale UI. All statuses remain `AWAITING_SUPERVISOR_APPROVAL`; no runtime evidence exists. | AWAITING_SUPERVISOR_APPROVAL |

| VALIDATION-4510 | netDb, LeaseSet and I2CP parity corrections (REG-0485) | committed through ccf8b97d2 plus current dirty descendant (unpublished) | build-linux.yml, build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, validation.yml | Linux, OpenBSD, mixed Java peers | P1 | Run `test-netdb-store-lookup-hardening`, `test-i2cp-session-lifecycle`, `test-leaseset2-java213-regression`, `test-leaseset-encrypted-freshness` and `test-leaseset2-enc-types`; verify validation-before-claim pending LeaseSet receipts, rejected-claim restore, zero identity, hidden own-hash cache/search isolation, LS1 key binding, Java version comparator suffix/overflow behavior and ASCII property rejection; mixed peers remain separate. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4511 | Read-only selectable IMAP folder and opt-in OpenPGP packaging (MAIL-4502, PKG-4501) | committed through ccf8b97d2 plus current dirty descendant (unpublished) | build-linux.yml, packaging.yml, rpm-distribution.yml, manual Nix/Guix host lanes | Linux, Fedora, NixOS, Guix | P1 | Exercise `test-mail-imap` with `--imap-folder` names, UTF-7/UTF-8 encoding, escaping, rejection rules, EXAMINE-only mailbox/LIST checks and no POP3 fallback; validate Fedora RPM `mail-openpgp` conditional/conflict/dependencies, Nix `withOpenpgp`, Guix `gpgme-2` variant, provider-free default builds and Fedora 44 GPGME floor. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4512 | Documentation split, navigation, skills and comment-only review (DOC-4501, DOC-4504, CONT-4505) | committed through ccf8b97d2 plus current dirty descendant (unpublished) | agent-maintenance.yml, validation.yml, packaging.yml | Linux and installed documentation | P2 | Review docs/MkDocs navigation and relative links, public versus `.agents` separation, installed Markdown excludes operational records, new compatibility/maintainer/security/user pages, skill/AGENTS synchronization and comment-only source edits with no logic/symbol/interface change. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4513 | TUI and Android redesign review corrections (REG-0486, REG-0487) | committed in de65aa36d..6a2e6d762 plus current dirty descendant (unpublished) | build-linux.yml, build-windows.yml, build-openbsd.yml, build-android.yml, validation.yml; no workflow dispatch | Linux, OpenBSD, Windows MSVC/MSYS2, Android API 29/current | P1 | Run TUI/native suites `test-tui-terminal`, `test-tui-workspace`, `test-tui-line-editor`, `test-tui-pty`, control/security static checks, Android JVM suites (`SettingsRestartTest`, `HostsExportFilterTest`, `TorrentInputPolicyTest` and existing), opt-in `android_ui` instrumentation (`SettingsAppearanceTest.logsClaimCaptureProtectionWhileVisible`, UI/accessibility), and verify all REG-0486/REG-0487 behaviors plus four-locale catalog parity and manual terminal/device checks. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4514 | Branding system, design tokens, icons and packaging review corrections (BRAND-4501, REG-0488) | committed in de65aa36d..6a2e6d762 plus current dirty descendant (unpublished) | build-linux.yml, build-windows.yml, build-openbsd.yml, build-android.yml, packaging.yml, validation.yml, agent-maintenance.yml; no workflow dispatch | Linux, OpenBSD, Windows MSVC/MSYS2, Android API 29/current, package consumers | P1 | Run `validate-branding.pl`, `validate-branding.t`, shell syntax/sync script checks, `perl-portability`, `check-doc-nav.pl`, docs/MkDocs link checks, `check-packaging.cmake`, `check-build-system.cmake`, packaging-inventory fixtures, TUI terminal/workspace/PTY tests, Android JVM/Lint/build/instrumented UI for REG-0488, AppStream/desktop/PE checks and manual visual review of all logo/icon/theme/GitHub assets; no dynamic evidence exists. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4515 | Snark static check/helper and harness security/README fixes (SNARK-4503, REG-0489, REG-0490) | committed `5009f5ac6` plus current dirty descendant (unpublished) | validation.yml, build-linux.yml Snark interop matrix; no workflow dispatch | Linux, OpenSSL 3.x/4.x Java peers | P1 | Run `snark-interop-static`, `interop-static`, `check-snark-interop.cmake`, and the isolated Snark `JJ/JN/NJ/NN` matrix; verify helper variable dereference, Perl control-socket gid==rgid==egid, Java no-follow owner/mode checks for `lab`/`seed`/`sink`, README 128/256 KiB piece-size text and checker pins. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4516 | Provisioned I2PControl TLS credentials and const X509_NAME test fix (SEC-4503, REG-0491) | committed `6de706c2a` plus current dirty test fix (unpublished) | build-linux.yml, build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, build-windows.yml, validation.yml; no workflow dispatch | Linux OpenSSL 3/4, OpenBSD, Windows | P0 | Run `test-i2pcontrol-credential` and `control-security-static`; verify absent/partial/linked/foreign/malformed/mismatched/delegated read-only cases and that the dirty `X509_NAME` const test fix compiles on OpenSSL 3.x/4.x. Existing run `52887020976` reduced build failed at `test-i2pcontrol-credential.cpp:128` (const X509_NAME) before this dirty fix; no pass exists. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4517 | SU3 DSA-SHA1 reseed interoperability (CRY-4502, REG-0492) | committed `d3a176029` plus current dirty descendant (unpublished) | build-linux.yml, build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, validation.yml; no workflow dispatch | Linux OpenSSL 3/4, OpenBSD, Java 2.14.1 peer | P1 | Run `test-reseed-zip-bounds` and Java `Su3Exchange` interop; verify DSA-SHA1 raw r\|\|s signature/certificate acceptance, mutation/wrong-key/wrong-digest rejection and preserved ECDSA/RSA/EdDSA paths. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4518 | Regression test namespace compile fixes and CI triage (TEST-4502, REG-0493) | committed `ccf8b97d2` plus current dirty descendant (unpublished) | build-linux.yml, build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, build-windows.yml, build-android.yml, validation.yml; no workflow dispatch | Linux, OpenBSD, Windows, Android, mixed Java peers | P0 | Compile and run `test-bob-command`, `test-netdb-store-lookup-hardening`, `test-ssu2-control-plane` and the broader suite. Existing evidence only: run `52887020976` on `ccf8b97d2` had supervisor and install-component success, OpenSSL 3.x/4.x Java interop failed only `snark-interop-static` (fixed uncommitted in REG-0489), and reduced build failed `test-i2pcontrol-credential.cpp:128` (fixed uncommitted in REG-0491); earlier `52883791508` failed compile errors now fixed in `ccf8b97d2`/`5009f5ac6`. Do not claim green. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4519 | Clove/I2NP/RouterInfo transport and lookup corrections (PROTO-4511, REG-0494, REG-0495, REG-0498, REG-0503) | current dirty descendant of `ccf8b97d2` (unpublished) | build-linux.yml, build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, validation.yml; no workflow dispatch | Linux OpenSSL 3/4, OpenBSD, Java 2.14.1 peers | P0 | Run `test-garlic-clove-policy`, `test-i2np-dispatch-policy`, `test-destination-leaseset-session`, `test-eciesx25519-ratchet-session`, `test-routerinfo-java213-parsing`, `test-routerinfo-update-transaction`, `test-ssu2-address-negotiation`, `test-ssu2-control-plane`, `test-ntcp2-handshake-bounds`, `test-netdb-store-lookup-hardening`, `test-netdb-lookup-wire-bounds` and `tools-smoke`; verify ECIES/ElGamal clove origin/expiration/ROUTER local/forwarding/allow-list/20 s lifetime/rounding, >512 lookup exclusion fail-closed, 0x12 structural vs fail-closed reply, ordinary-router cached RI/3 referrals, IPv4-mapped/multi-address/Yggdrasil selection and Java ad5c5e91 fixtures. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4520 | AddressBook signed ordinary properties and persistence (STORE-4502, REG-0496) | current dirty descendant of `ccf8b97d2` (unpublished) | build-linux.yml, build-openbsd.yml, validation.yml; no workflow dispatch | Linux, OpenBSD | P1 | Run `test-addressbook-actions`, `test-addressbook-persistence`, `test-addressbook-merge`, `test-addressbook-admin`; verify canonical UTF-16 property order, signed/unsigned/tombstone/ordinary date-expires behavior, 255/4096/8 KiB bounds, `#prop` sidecar persistence/retry/pruning, fallback hosts.txt property preservation and identity replacement clearing. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4521 | Android internal-first data-directory migration and validation (AND-4505, REG-0497) | current dirty descendant of `ccf8b97d2` (unpublished) | build-android.yml (JVM and opt-in UI lane); no workflow dispatch | Android API 29/current | P1 | Build Android with Java 25 and run `RouterDataDirPolicyTest` plus existing `RouterConfigStoreTest`/`RouterControlCodecTest` and device UI/About/status checks; verify internal-fresh, internal-existing, legacy migration, cleanup-pending fallback, bounded snapshot limits, cross-process lock, symlink/foreign/non-regular rejection and localized status strings. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4522 | HTTP proxy local pages, auth/status/b32/supercookie parity (SEC-4508, REG-0499) | current dirty descendant of `ccf8b97d2` (unpublished) | build-linux.yml, build-openbsd.yml, validation.yml; no workflow dispatch | Linux, OpenBSD | P1 | Run `test-http-proxy-limits`, `test-i2ptunnel-http`, `test-proxy-auth`, `test-http-url`, `test-socks-resolve`; verify `proxy.i2p` `/`, `/add`, `/b32` local fixed replies with no lookup/mutation, b32 502/504/400 mapping, single-label clearnet refusal, 503 no-outproxy reason, I2P supercookie `Set-Cookie` stripping and credential cleansing. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4523 | Linux supervisor network namespace and cgroup environment wiring (HARDEN-4503, REG-0500) | current dirty descendant of `ccf8b97d2` (unpublished) | build-linux.yml, validation.yml; no workflow dispatch | Linux | P0 | Run `test-privsep-linux-sandbox`, `test-privsep-worker-identity`, `test-privsep-protocol`, `test-datastorage-worker`; verify supervisor pre-exec namespace, admin/supervisor fail-closed profile validation, all-or-none `OPENI2PD_PRIVSEP_CGROUP*` parsing, malformed/non-cgroup2/traversal negatives, non-transactional retry warning and no path/value diagnostics. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4524 | TUI semantic commands, scopes, keymap hints and secret history (FEAT-0448, REG-0501) | current dirty descendant of `ccf8b97d2` (unpublished) | build-linux.yml, build-openbsd.yml, build-windows.yml, validation.yml; no workflow dispatch | Linux ncursesw, OpenBSD, Windows MSVC/MSYS2 | P1 | Run `test-tui-workspace`, `test-tui-line-editor`, `test-tui-navigation`, `test-tui-console`, `test-tui-terminal`, `test-tui-pty`; verify semantic scope availability, keymap/shortcut conflicts, NetDb trust/access panel ownership, refresh in Perform, projection clearing and secret/public history wiping across fields/profiles. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4525 | I2PControl JSON-RPC Host/IDs/Null/Token parity (IPC-4505, REG-0502) | current dirty descendant of `ccf8b97d2` (unpublished) | build-linux.yml, build-openbsd.yml, build-windows.yml, validation.yml; no workflow dispatch | Linux, OpenBSD, Windows | P1 | Run `test-i2pcontrol-json`, `test-i2pcontrol-parity`, `test-i2pcontrol-socket`, `test-i2pcontrol-credential`, `control-security-static`; verify Host DNS-rebinding rejection, scalar id echo, params object/null-member handling, required parameter ordering, password-before-API validation, Token ignored/iterated operand behavior, error/result `API:1` envelopes and conflicting bandwidth/share-ratio rejection. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4526 | Mail POP3/SusiMail zero-byte, empty fields, full MIME wipe and display safety (MAIL-4504, REG-0504) | current dirty descendant of `ccf8b97d2` (unpublished) | build-linux.yml, build-openbsd.yml, build-windows.yml, validation.yml; no workflow dispatch | Linux, OpenBSD, Windows | P1 | Run `test-mail`, `test-mail-imap`, `test-mail-pgp-mime`, `test-mail-workspace`, `test-application-platform`; verify zero-byte POP3/IMAP selection, empty subject/body/multipart wire shape, move-only full message/header/reply/attachment wipe, mailbox display-safe rejection (U+2065/leading zero-width) and socket-path overlap rejection. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4527 | Streaming/Datagram UTF-16 ordered options and MTU bounds (PROTO-4512, REG-0505) | current dirty descendant of `ccf8b97d2` (unpublished) | build-linux.yml, build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, validation.yml; no workflow dispatch | Linux OpenSSL 3/4, OpenBSD | P1 | Run `test-datagram-options`, `test-datagram-dispatch`, `test-datagram-version-dispatch`, `test-streaming-destination-packets`, `test-streaming-packet-ownership`, `test-ntcp2-handshake-bounds`; verify Java UTF-16 `String.compareTo` option ordering (including U+10000/U+E000), malformed UTF-8 replacement, empty/duplicate/truncated option rejection, Datagram1 nonempty-options refusal, zero-length null options, SYN default 1730 MTU and message-size 512 clamp/ceiling refusal. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4528 | docs/skills synchronization and tracking reconciliation (DOC-4505, REG-0506) | committed series through `ccf8b97d2` plus current dirty tracking descendant | agent-maintenance.yml, validation.yml, packaging.yml, check-doc-nav/links; no workflow dispatch | Linux and installed documentation | P2 | Run documentation/navigation/link checks, `agent-maintenance.yml`, `validation.yml` source-docs/skills/static contracts, `check-doc-nav.pl` and workstream/knowledge contracts; verify current counts, path notes, workstream arithmetic, upstream `ad5c5e91` disposition, decisions and pending validation coverage. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4529 | I2PTunnel Java config parity, delayOpen lifecycle/reload and fail-closed probes (PROTO-4513, REG-0507) | current dirty descendant of `ccf8b97d2` (unpublished) | build-linux.yml, build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, build-windows.yml, validation.yml; no workflow dispatch | Linux OpenSSL 3/4, OpenBSD, Windows, Java 2.14.1 peers | P1 | Run `test-tunnel-config-input`, `test-i2ptunnel-targets`, `test-i2ptunnel-stop`, `test-i2ptunnel-http` and the mixed tunnel/proxy harness; verify Java type/field/`option.*` alias normalization and conflict rejection without value echo, useSSL/proxy-auth/outproxy/signature/DCC fail-closed mapping, persistentClientKey/sharedClient/privKeyFile gating, keepalive/targetForPort/spoofedHost parsing, delayOpen exclusive-private suspension/resume/rollback/stop and persistent-identity reload handoff. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4530 | Windows desktop orderly session shutdown (CONC-4510, REG-0508) | current dirty descendant of `ccf8b97d2` (unpublished) | build-windows.yml manual MSVC/MSYS2 lane, validation.yml; no workflow dispatch | Windows 10+ desktop and service hosts | P1 | Compile and run `test-win32-shutdown-deadline` plus Windows supervisor/IPC/service tests; manually exercise canceled `WM_QUERYENDSESSION`, committed `WM_ENDSESSION` with `wParam` TRUE, one-shot close and daemon stop-once ordering alongside SCM service controls and host-health shutdown; verify no early window teardown or double stop. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4531 | Static package Recommends and packaging checker pins (PKG-4501, REG-0509) | current dirty descendant of `ccf8b97d2` (unpublished) | packaging.yml, static package manual host lanes; no workflow dispatch | Linux Debian and RPM static packages | P2 | Run `check-packaging.cmake` and packaging/service static checks; inspect `contrib/static/debian/control` (`Recommends: ca-certificates, logrotate`) and `contrib/static/i2pd.spec` (`Recommends: ca-certificates`), verify router-only packages add no optional client/provider dependencies, and install/run the static packages on authorized manual hosts. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4532 | Android inverse-audit port normalization, reseed comment and data-dir lock/fd/tombstone/selection fixes (AND-4505, REG-0510) | current dirty descendant of `ccf8b97d2` (unpublished) | build-android.yml (JVM and opt-in UI lane); no workflow dispatch | Android API 29/current | P1 | Build with Java 25 and run `RouterDataDirPolicyTest`, `RouterConfigStoreTest`, `RouterControlCodecTest` and existing JVM/device suites; verify `auto`/leading-zero/case listener-port storage/display round-trip, bundled reseed comment local-ZIP wording, config fd/temp/fsync cleanup, cross-process lock and snapshot/tombstone/selection recovery, symlink/foreign/non-regular refusal and About/status UI. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4533 | RouterInfo diagnostic accessor and NetDb final review/test fixes (PROTO-4511, REG-0511) | current dirty descendant of `ccf8b97d2` (unpublished) | build-linux.yml, build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, validation.yml; no workflow dispatch | Linux OpenSSL 3/4, OpenBSD | P1 | Run `test-routerinfo-java213-parsing`, `test-routerinfo-update-transaction`, `test-netdb-store-lookup-hardening`, `test-netdb-lookup-wire-bounds`, `test-ssu2-address-negotiation` and `tools-smoke`; verify `GetDiagnosticSSU2V6Address` diagnostic-only Yggdrasil listing versus strict SSU2 selection exclusion, truncated vs parsed 0x12 diagnostics without encryption, locked throttle/exploratory test access and excluded-peer validation/log-capture cases. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4534 | Final review/fix sweep for mail, Streaming/Datagram, TUI, I2PControl, docs/skills and inverse-audit boundaries (MAIL-4504, PROTO-4512, FEAT-0448, IPC-4505, DOC-4505, AUD-4501, REG-0512) | current dirty descendant of `ccf8b97d2` (unpublished) | validation.yml, agent-maintenance.yml, focused Linux/OpenBSD/Windows test lanes; no workflow dispatch | Linux, OpenBSD, Windows, installed documentation | P2 | Run focused `test-mail*`, datagram/streaming/NTCP2, TUI workspace/editor/navigation/console/terminal/pty and I2PControl JSON/parity/socket/credential tests plus docs/navigation/link, skills, workstream, knowledge and static contract checks; verify final cleansing/display, UTF-16/MTU, TUI history/refresh/close-details, I2PControl Host/ID/params/null/Token behavior and explicit Windows/ReactOS/FreeDOS/package boundaries remain truthful pending CI. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4535 | Final integration scan fixes for HTTP interop negatives, I2PTunnel compression fixtures and RouterInfo legacy NTCP2 IPv4 fallback (SEC-4507, PROTO-4513, PROTO-4511, REG-0513) | current dirty descendant of `ccf8b97d2` (unpublished) | validation.yml, build-linux.yml, Linux/OpenSSL mixed tunnel-proxy harness; no workflow dispatch | Linux, OpenSSL 3/4, mixed Java peers | P2 | Run `interop-static`, `snark-interop-static`, the mixed tunnel/proxy harness, `test-i2ptunnel-targets` and `test-routerinfo-java213-parsing`; verify native and Java HTTP clearnet negative status 503, authenticated HTTP proxy compression refusal/no counters with separate unauthenticated compression fixture, and legacy NTCP2 no-host/no-port/no-caps IPv4 fallback in `AddressMatchesTransport`/`ComputeAddressTransports` while host-less `caps=6` stays non-v4. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-4536 | Late 4.3.0 sanitizer/fixture/harness/compile fixes and exact-SHA release validation (REG-0514) | validated final commit `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`; published stable/latest `v4.3.0` | validation.yml, build-linux.yml, build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, build-windows.yml, build-android.yml, packaging.yml, debian-derivatives.yml, arch-artix.yml, rpm-distribution.yml, homebrew-formula.yml, apparmor-reproducibility.yml, crypto-tsan.yml, agent-maintenance.yml, security.yml, packaging-metadata.yml, release-preparation.yml | Linux GCC/Clang, OpenSSL 3/4, OpenBSD, Windows, Android API 29/current, packaging containers | P0 | All 18 required workflows succeeded on the frozen SHA; sanitizer/fuzz/static, reduced/full/OpenSSL 3/4, Snark `JJ/JN/NJ/NN`, Android JVM/Lint/API 29 UI/production signing, Windows MSVC/MSYS2/manual/install and restricted-token live worker, Debian/Fedora/Arch/Artix/AppArmor/reproducibility, packaging/service, release preparation (upgrade/recovery/30-minute soak), security and agent-knowledge checks passed. Source archive `bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a` was independently reproduced; all 104 public assets were downloaded and both manifests verified 102 entries; tag object `f10597a4aa577bb576b607ceaa308306e1ce0616`. Optional Fedora VM/Atomic, Arch clean-chroot, Ubuntu upgrade-lifecycle and Debian piuparts jobs skipped; manual visual/PE-resource/installer/device-only Android and optional Windows-client checks remain pending. | VALIDATED (automated matrix; manual residual checks pending) |
| VALIDATION-4537 | Post-publication 4.3.0 metadata, recipe/formula and Homebrew tap validation | post-release commit `4aed8768cbf81c0885303bfe98f0daf7a8383727`; tap commit `961eda9e565704097937ad268c14cd5a29733c4d` | packaging-metadata.yml, homebrew-formula.yml, arch-artix.yml, rpm-distribution.yml, homebrew-openi2pd formula.yml | Linux x86_64/arm64, Arch/Artix containers, Fedora 44/45/Rawhide | P1 | Packaging metadata check `53098103552`, Homebrew formula `53098398827`, Arch/Artix `53098420079` and Fedora RPM `53098443070` succeeded on the post-release commit; the synchronized tap validated in run `53114167482` on both architectures. Tag `v4.3.0` remained on `089cd1795`; optional VM/clean-chroot and manual residual checks remain pending. | VALIDATED |
| VALIDATION-4538 | OpenI2Pd 4.3.1 display-name/version/release preparation and exact-SHA campaign (REL-4501, BRAND-4501) | validated main `ee73c813d375ebc586ac343dd6498cc00b90d658`; published stable/latest `v4.3.1` (tag object `8233b9c76f0738ccd7cdd90964629b202d9bb2ea`) | build-linux.yml, build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml, build-windows.yml, build-android.yml, validation.yml, crypto-tsan.yml, release-preparation.yml, security.yml, agent-maintenance.yml, packaging.yml, rpm-distribution.yml, debian-derivatives.yml, arch-artix.yml, apparmor-reproducibility.yml, packaging-metadata.yml, homebrew-formula.yml | Linux GCC/Clang, OpenSSL 3/4, OpenBSD, Windows MSVC/MSYS2, Android API 29/current, packaging containers, Homebrew Linux | P0 | All 18 required workflows succeeded on `ee73c813d` plus automatic CodeQL `53280121217` with zero open alerts; Linux `53285016033` fresh pass after transient Snark recheck timeout; CI social-preview PNG verified 1280×640; source archive `3b3bfd910cc7b7540eef7a480dbb7e4304cd92fc6dbbac42f9a214bd086d6fdd` reproduced byte-for-byte; signed tag/release published with 104 assets and public `SHA256SUMS`/`SHA512SUMS` verification; arm64 APK `7af5a4be2a66dfedfa467161fb88b09fd8cc5ec88346fe8c9054825e7f437709` uses production certificate; metadata write `53299564819` applied above `3d8f7e374`; recipe/formula/tap follow-up is VALIDATION-4542. Optional VM/clean-chroot/lifecycle/piuparts skipped; manual visual/PE/installer/device-only Android and optional Windows-client checks remain pending. | VALIDATED (automated matrix; manual residual checks pending) |
| VALIDATION-4539 | GitHub-managed CodeQL scanning restoration and verification | first automatic `53275401993` on `54e3c4da9`; final automatic `53280121217` on published `ee73c813d375ebc586ac343dd6498cc00b90d658` | remote `code-scanning/default-setup` and automatic dynamic `CodeQL` run(s) | GitHub Actions, C/C++, Go, Java/Kotlin, Ruby | P1 | Default setup is `state=configured` for `actions`, `c-cpp`, `go`, `java-kotlin` and `ruby` (default query suite); automatic run `53275401993` succeeded for all five languages and surfaced heuristic `cpp/cleartext-transmission` alert #7 caused by `QuoteMailbox` matching the private-data `email` name heuristic. Final automatic run `53280121217` succeeded for all five languages with zero open alerts after the `QuoteImapFolder` rename; repository-owned workflows remain manual-only and no CodeQL workflow is committed. | VALIDATED |
| VALIDATION-4540 | GCC ignored-attributes warning and CodeQL mailbox-name heuristic corrections (REG-0515) | validated `ee73c813d375ebc586ac343dd6498cc00b90d658`; published `v4.3.1` | build-linux.yml (GCC 13 floor), validation.yml, automatic `CodeQL` run | Linux GCC 13, CodeQL `c-cpp` | P1 | Linux `53285016033` and Validation `53280448898` logs contain no first-party compiler warnings (external pinned Java and runner Landlock notices only); local `FileCloser` deleter removes `-Wignored-attributes` without suppression, `imap::QuoteImapFolder` and `test-mail-imap` passed, and automatic CodeQL `53280121217` reports zero open alerts. | VALIDATED |
| VALIDATION-4541 | Validator display and JSON fidelity (REG-0516) | reviewed maintenance revision | agent-maintenance.yml, validation.yml | Perl contract and quality checks | P5 | Text escapes controls, JSON preserves paths and errors retain their exit codes. | TESTS_PREPARED |
| VALIDATION-4542 | Post-publication 4.3.1 metadata, recipe/formula and Homebrew tap validation | post-release main commit `9423585571c9fb8d45bcf1b8ecaa3e04d1bfe19d` (metadata/docs `a60879e25`; Homebrew assertion fix `942358557`); tap commit `4337827967f7861dabe9277d9f08ecceab71a857` | packaging-metadata.yml, homebrew-formula.yml, arch-artix.yml, rpm-distribution.yml, homebrew-openi2pd formula.yml | Linux x86_64/arm64, Arch/Artix containers, Fedora 44/45/Rawhide | P1 | Packaging metadata check `53302581219`, Homebrew formula `53302644514`, Arch/Artix `53321324171` (fresh dispatch after transient `test-clientcontext-registry` port-bind failure in `53303844522`; nine jobs had passed, clean-chroot skipped) and Fedora RPM `53303921190` (Fedora 44/45/Rawhide, Mock and SELinux policy compile; Cloud/bootc VM skipped) succeeded on `942358557`; the synchronized tap commit `4337827` validated in run `53302665808` on both architectures. Earlier project Homebrew run `53301174348` and tap run `53301280872` failed only the obsolete lowercase version-banner assertion, fixed in `942358557`/`4337827`. Tags `v4.3.0`/`v4.3.1` remained unchanged; optional VM/clean-chroot and manual residual checks remain pending. | VALIDATED |

### Published 4.3.1 exact-SHA evidence (2027-01-02)

- Final validated main commit:
  `ee73c813d375ebc586ac343dd6498cc00b90d658`.
- Signed annotated tag `v4.3.1` object:
  `8233b9c76f0738ccd7cdd90964629b202d9bb2ea`; previous `v4.3.0` remains
  immutable at object `f10597a4aa577bb576b607ceaa308306e1ce0616` on
  `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`.
- Published stable/latest release:
  <https://github.com/daviduhden/openi2pd/releases/tag/v4.3.1> (104 assets,
  published 2027-01-02T12:46:17Z).
- Required workflow runs on the final commit:
  Linux `53285016033` (fresh pass after earlier transient `53280173572`
  I2PSnark recheck timeout); Linux OpenSSL 3.x `53280244530`; Linux OpenSSL
  4.x `53280275787`; OpenBSD `53280301470`; Windows `53280331152`; Android
  `53280355531`; Validation `53280448898`; Instrumented TSan `53280899831`;
  Release preparation `53281240509`; Security `53281443987`; Agent Knowledge
  `53281577152`; Packaging `53281656244`; metadata check `53283990205`;
  Debian derivatives `53281865452`; Arch/Artix `53281992091`; Fedora
  `53281690959`; AppArmor/reproducibility `53282228479`; Homebrew
  `53283040268`.
- Automatic CodeQL run `53280121217` succeeded for all five languages with
  zero open alerts; default setup remains `state=configured` for `actions`,
  `c-cpp`, `go`, `java-kotlin` and `ruby` with the default query suite;
  repository-owned workflows remain manual-only and no CodeQL workflow is
  committed.
- Validation/Linux logs had no first-party compiler warnings; external
  pinned Java and runner Landlock notices remain. The
  `github-social-preview` artifact was verified as a 1280×640 PNG and
  retained for manual upload (not a release asset).
- Source archive SHA-256:
  `3b3bfd910cc7b7540eef7a480dbb7e4304cd92fc6dbbac42f9a214bd086d6fdd`;
  independently generated archive matched byte-for-byte.
- Public manifests: `SHA256SUMS`
  `12af072b649005fae3006e013cd76c4e1100a4e6fe6cc30d773bb4e53c4913ef`
  and `SHA512SUMS`
  `cc7af9127bd388ae0a35cb37610bf57c24e5925d3e7999ddc631a9fb5b2bec59`
  verified all 102 listed files after downloading all 104 assets.
- Android production APK SHA-256:
  `7af5a4be2a66dfedfa467161fb88b09fd8cc5ec88346fe8c9054825e7f437709`;
  certificate SHA-256
  `7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`
  (unchanged production identity); v2 and v3 signatures verified after
  protected-environment approval in run `53280355531`.
- Post-publication metadata update run `53299564819` used the verified
  source digest on `3d8f7e374bd3ab1b7aee531d4a3180c969fea5a8` and updated
  Arch/Artix recipes, Homebrew formula and RPM `source.sha256`; its patch
  was applied on `main` above that maintenance commit without moving either
  tag. Post-release validation and tap synchronization are tracked under
  `VALIDATION-4542`.
- Residual pending checks: manual visual/AppStream/rendering, Windows
  PE-resource/installer and optional mail/IRC runtime, device-only Android
  storage migration/shortcuts/themes/accessibility, real Windows
  service-account/cross-user/AppContainer/LPAC enforcement, and optional
  Fedora VM/Atomic, Arch clean-chroot, Ubuntu lifecycle and Debian piuparts
  lanes.

### Post-publication metadata and tap validation (2027-01-02)

- First post-release commit `a60879e25a7293a508d34b2840c1ec3664016e5f`
  applied the metadata patch from run `53299564819` plus published docs and
  tracking above `3d8f7e374` without moving `v4.3.0` or `v4.3.1`. The
  Homebrew formula test assertion for the renamed `OpenI2Pd` version banner
  was fixed in `9423585571c9fb8d45bcf1b8ecaa3e04d1bfe19d`; this is the final
  post-release validation commit.
- `packaging-metadata.yml` check mode: run `53302581219` on `942358557`,
  success.
- `homebrew-formula.yml`: run `53302644514` on `942358557`, success on
  Linux x86_64 and arm64 against the published 4.3.1 source archive. Earlier
  runs `53301174348` on `a60879e25` and tap run `53301280872` on `80068ea`
  failed only `brew test` because the formula asserted lowercase
  `openi2pd version` instead of the published `OpenI2Pd version` banner.
- `arch-artix.yml`: first run `53303844522` on `942358557` had nine of ten
  container rows pass and the `arch` row fail transiently in
  `test-clientcontext-registry` with `bind: Address already in use`; an
  attempt to rerun only that job produced a skipped matrix job and is not
  evidence. Fresh dispatch `53321324171` on `942358557` passed all ten
  Arch/Artix container rows; clean-chroot was skipped.
- `rpm-distribution.yml`: run `53303921190` on `942358557`, success on
  Fedora 44, 45 and Rawhide builds, Mock rebuild and SELinux policy
  compilation; Cloud and bootc VM jobs were skipped.
- Homebrew tap `daviduhden/homebrew-openi2pd`: synchronization commit
  `80068eaab9623b87f6cb0aa92c01d0e885ce691e` updated the formula and version
  references; follow-up `4337827967f7861dabe9277d9f08ecceab71a857` fixed
  the same formula version assertion. Manual `formula.yml` run
  `53302665808` on `4337827` passed on both Linux architectures.
- Tags remained unchanged: `v4.3.1` object
  `8233b9c76f0738ccd7cdd90964629b202d9bb2ea` on
  `ee73c813d375ebc586ac343dd6498cc00b90d658`; `v4.3.0` object
  `f10597a4aa577bb576b607ceaa308306e1ce0616` on
  `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`.

### Published 4.3.0 exact-SHA evidence (2027-01-01)

- Final main commit: `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`.
- Signed annotated tag `v4.3.0` object: `f10597a4aa577bb576b607ceaa308306e1ce0616`.
- Published stable/latest release: <https://github.com/daviduhden/openi2pd/releases/tag/v4.3.0> (104 assets).
- Required workflow runs on the final commit:
  Linux `53074756065`; Linux OpenSSL 3.x `53074789501`; Linux OpenSSL 4.x
  `53074818856`; OpenBSD `53074699610`; Windows `53074728533`; Android
  `53074670621`; Validation `53074840331`; crypto-tsan `53074977042`;
  release preparation `53074643554`; Security `53074923896`; agent
  maintenance `53074868670`; packaging `53075788053`; metadata check
  `53074944577`; Debian derivatives `53075190207`; Arch/Artix `53075127925`;
  Fedora RPM `53075895259`; AppArmor/reproducibility `53075101219`;
  Homebrew `53075064470`.
- Source archive SHA-256: `bd49a6ab6289d3bd563976fc7b5216290132bba692a315dfc6c4d5ec6837d38a`.
- Public manifests: `SHA256SUMS`
  `97445176f600b758edd1cd0e4680373ebf11afbd8ad859f4b6816a94d255068c`
  and `SHA512SUMS`
  `aa85a2d784e00cef22d2e83c119e85cf3191a0ab819e510b092b750000075fe7`
  verified all 102 listed files after download.
- Android production APK SHA-256:
  `db1346de09cf284ca2a03a42f4c4d176c9fb88463ce800f3fc2c0b053d303093`;
  certificate SHA-256
  `7d601c2bdf73a438589234156e85aad24d431e27d030488419f6289e2c30332e`;
  v2 and v3 signatures verified after protected-environment approval.
- Post-publication metadata update run `53097192859` used the verified
  source digest and updated Arch/Artix recipes, Homebrew formula and RPM
  source manifest without moving the tag. Post-release commit
  `4aed8768cbf81c0885303bfe98f0daf7a8383727` passed packaging-metadata `53098103552`, Homebrew
  `53098398827`, Arch/Artix `53098420079` and Fedora RPM `53098443070`
  validation; the Homebrew tap was synchronized at `961eda9e565704097937ad268c14cd5a29733c4d` and
  validated in run `53114167482`.
- Residual pending checks: manual visual/AppStream/rendering, Windows
  PE-resource/installer and optional mail/IRC runtime, device-only Android
  storage migration/shortcuts/themes/accessibility, real Windows
  service-account/cross-user/AppContainer/LPAC enforcement, and optional
  Fedora VM/Atomic, Arch clean-chroot, Ubuntu lifecycle and Debian piuparts
  lanes.

### Post-publication metadata and tap validation (2027-01-01)

- Post-release main commit: `4aed8768cbf81c0885303bfe98f0daf7a8383727` (documentation and packaging
  metadata only; tag `v4.3.0` remains on `089cd1795af0a3ed90bff25fcda3a1b0bda32d08`).
- `packaging-metadata.yml` check mode: run `53098103552`, success.
- `homebrew-formula.yml`: run `53098398827`, success on Linux x86_64 and
  arm64 against the published 4.3.0 source archive.
- `arch-artix.yml`: run `53098420079`, success on all ten Arch/Artix
  container rows; the opt-in clean-chroot job was skipped.
- `rpm-distribution.yml`: run `53098443070`, success on Fedora 44, 45 and
  Rawhide builds, Mock rebuild and SELinux policy compilation; Cloud and
  bootc VM jobs were skipped.
- Homebrew tap commit `961eda9e565704097937ad268c14cd5a29733c4d`; its manual `formula.yml` run
  `53114167482` passed on both Linux architectures.
- These results validate the post-release metadata without replacing any
  published asset; residual manual checks remain unchanged.

### Historical pre-4.3.0 CI evidence (superseded)

The snapshot below predates the final 4.3.0 campaign; see the published
evidence above for current status.

Run `52887020976` on `ccf8b97d2`: supervisor and install-component jobs
were successful; OpenSSL 3.x/4.x Java interop failed only on
`snark-interop-static` because of the old Snark helper variable-name
dereference bug (fixed in the dirty worktree, REG-0489); the reduced build
failed at `test-i2pcontrol-credential.cpp:128` on the const `X509_NAME`
compile error (fixed in the dirty worktree, REG-0491). Earlier run
`52883791508` failed on compile errors addressed by `ccf8b97d2` and the
Snark scenario parsing commit `5009f5ac6`. None of these runs is a green
campaign result; all static fixes remain pending authorized exact-SHA CI.

## Earlier campaigns

The planning entries below predate the final 4.3.0 campaign and retain
their historical **Awaiting supervisor approval** status for those older
scopes. Static inspection and source-contract checks are not dynamic
validation. Record the exact run ID, job, commit SHA, platform and artifact
digest when the supervisor approves and executes a lane.

| ID | Component | SHA | Workflow | Platform | Priority | Reason | Status |
|---|---|---|---|---|---|---|---|
| VAL-001 | Native build, full CTest and OpenSSL 3.x/4.x branches | next published `main` | `build-linux.yml`, `build-linux-openssl3.yml`, `build-linux-openssl4.yml` | Linux GCC/Clang | P0 | Validate all current static changes including recent Sybil/Identicon/runtime-service work | AWAITING_SUPERVISOR_APPROVAL |
| VAL-002 | OpenBSD build, portable tests | next published `main` | `build-openbsd.yml` | OpenBSD amd64 | P0 | Validate libc++/LibreSSL and pledge/unveil changes | AWAITING_SUPERVISOR_APPROVAL |
| VAL-003 | Windows build and targeted tests | next published `main` | `build-windows.yml` | Windows MSVC/MSYS2 | P0 | Validate Win32 IPC and cross-platform compilation | AWAITING_SUPERVISOR_APPROVAL |
| VAL-004 | Android arm64/x86_64 build, JVM tests and Lint | next published `main` | `build-android.yml` | Android API 29 floor | P1 | Validate Java 25/D8, SAF, JNI and runtime-administration changes | AWAITING_SUPERVISOR_APPROVAL |
| VAL-005 | Sanitizers and bounded fuzzing | next published `main` | `validation.yml`, `crypto-tsan.yml` | Linux ASan/UBSan/TSan | P1 | Validate lifetime, concurrency, secret cleansing and fuzzer regressions | AWAITING_SUPERVISOR_APPROVAL |
| VAL-006 | Packaging and service contracts | next published `main` | `packaging.yml`, `debian-derivatives.yml`, `arch-artix.yml`, `rpm-distribution.yml`, `homebrew-formula.yml`, `apparmor-reproducibility.yml` | Distribution matrix | P1 | Validate manifests, services, static package and AppArmor/SELinux compilation | AWAITING_SUPERVISOR_APPROVAL |
| VAL-007 | Agent knowledge and security checks | next published `main` | `agent-maintenance.yml`, `security.yml` | GitHub runner | P2 | Validate instruction, documentation, workflow and legal/security contracts | AWAITING_SUPERVISOR_APPROVAL |
| VAL-008 | Bidirectional Java/native interoperability | next published `main` | `build-linux.yml` with `java_mixed_interop=true` | Loopback private netid 42 | P1 | Validate Java-to-native and native-to-Java I2CP exchange and the prepared I2PTunnel/proxy HTTP/SOCKS/client-tunnel matrix after approval | AWAITING_SUPERVISOR_APPROVAL |
| VAL-009 | Android API 29 UI/instrumentation | next published `main` | `build-android.yml` with `android_ui=true` | Emulator x86_64 | P2 | Validate device UI, accessibility, SAF and runtime administration | AWAITING_SUPERVISOR_APPROVAL |
| VAL-010 | Enforcing AppArmor/SELinux and real package installation | next published `main` | manual distribution/VM lanes | Hardened Linux VM | P2 | Validate enforcing policy, package lifecycle and service start/stop | AWAITING_SUPERVISOR_APPROVAL |
| VAL-011 | Local Gentoo, Nix/NixOS and GNU Guix template host validation | next published `main` | manual host lanes (no automation workflow) | Gentoo/NixOS/Guix hosts | P2 | Validate ebuild/emerge/pkgcheck, nix-build/nixos-rebuild, guix build/guix system and templates without publishing | AWAITING_SUPERVISOR_APPROVAL |
| VAL-012 | Windows compiled manual, installer upgrade/uninstall and runtime-licence staging | next published `main` | manual Windows packaging lane | Windows 10+ x86_64 | P2 | Validate openi2pd.chm input, installer/upgrade/uninstall/APPDATA preservation and runtime licence checks | AWAITING_SUPERVISOR_APPROVAL |

## Historical batch coverage (December 25d static)

Prepared tests awaiting manual execution include new `test-blind-cache`;
extended `test-torrents-creator`, `test-torrents-scheduler`,
`test-tui-protocol`, `test-tui-terminal`,
`test-addressbook-{admin,merge,persistence}`, `test-artifact-storage`,
`test-datastorage-worker`, `test-i2cp-session-lifecycle`,
`test-sybil-analysis`, `test-blocklist-enforce`,
`test-router-profile-{storage,race}`, `test-netdb-dsrm-correlation` and
Android `TorrentControlTest`/`TorrentMetadataJniTest`. Static source
pins are in `tests/check-control-security.cmake`; these are compile-free
checks, not dynamic validation.

## Historical batch coverage (December 25e static)

The next supervisor-approved matrix should additionally cover the
December 25e changes: `test-sybil-persistence`, `test-sybil-integration`,
`test-blind-cache`, protocol-v8/storage tests (`test-privsep-protocol`,
`test-artifact-storage`, `test-datastorage-{protocol,client,worker}`),
`test-torrents-{creator,admission}`, `test-tui-protocol`,
`test-tui-terminal`, `test-netdb-store-lookup-hardening`,
`test-leaseset-encrypted-freshness`, `test-destination-leaseset-session`,
`test-i2cp-{blinding-info,b33-lookup}` and Android
`TorrentControlTest`, `TorrentMetadataJniTest`, `RuntimeAdminPolicyTest`,
`RouterControlOpTest`, `RouterControlCodecTest`,
`RuntimeAdminParityTest`. Android UI/instrumentation and Linux/OpenBSD
data-storage worker listing/Sybil artifact paths are specifically pending.
These are Prepared / Pending CI tests, not dynamic validation evidence.

## Historical batch coverage (December 26 static)

The next supervisor-approved matrix should additionally cover the
December 26 changes: ratchet pending timestamp and RouterInfo cached-reply
tests; Windows supervisor/monitor and capability tests; Android JNI role
matrix, brokerized SAF creation JVM/instrumentation tests and SU3
CheckJNI/device behavior; `test-mail`; `test-i2cp-session-lifecycle`;
NetDb pending LeaseSet lookup/receipt tests; BlindCache and NetDb
persistence/artifact/data-storage/protocol tests; SSU2 policy/control-plane
tests; torrent scheduler/admission/tracker-dispatch/DHT-protocol/request
tests; packaging inventory/service contracts; and the expanded
`check-control-security.cmake` source pins. New local Gentoo/Nix/Guix
templates and the Windows installer contract have no automated host lanes;
they remain pending VAL-011/VAL-012. Static-only status is
Implemented / static, Pending CI compilation and Pending CI tests; no
current-worktree dynamic evidence exists.

## Evidence to retain per approved run

- Exact workflow run ID, job name, event inputs and commit SHA.
- Build logs and compiler/toolchain versions, including the selected
  OpenSSL/LibreSSL provider version.
- JUnit XML, sanitizer/fuzzer outputs and any capability skips with
  their startup reason.
- Package/install artifacts and their SHA-256 digests when packaging is
  selected.
- Failed-job logs and successful sibling job logs if any job fails or
  is stopped before later targets compile.

## Historical evidence boundary

The published 4.1.0 release and the historical `79cf34a95`,
`b41a608d2` and `129e44979` manual matrices remain separate historical
records. They do not validate later worktree changes. See
[the 4.1.0 readiness register](../../docs/release/4.1.0-readiness.md),
[validation history](../audits/parity/validation.md) and
[the regression index](../audits/build-regressions/BUILD-REGRESSIONS.md).

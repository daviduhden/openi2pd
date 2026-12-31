<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Pending checks for the reviewed features

All rows below are **AWAITING_SUPERVISOR_APPROVAL**; no validation, test,
build, validator or workflow has run for the current source. Record the exact
native revision and [Java commit](reference.md) before any campaign. Historical
4.2.0 runs and the checked-in 2.13.0-derived fixture corpus do not validate
this tree or the `i2p-2.14.1` target. The native fixtures belong to the
torrent-enabled Linux CTest suite in `build-linux.yml` with
`linux_floor_toolchains` enabled. Android unit coverage belongs to
`build-android.yml`. Enable `java_mixed_interop` for the SAM probe and mixed
lanes after I2CP delivery; those lanes have no current-source run, and the
tightened proxy probe requires the Java SOCKS refusal sequence `reply=2,4`
plus exact EOF rather than the historical `PROXY_PROBE_OK socks-negative reply=2` record.
The other mixed observations require separate supervision and setup. Full
source reasons and platform lanes are in
[PENDING-VALIDATIONS](../ci/PENDING-VALIDATIONS.md).

## Pending validation register

| Validation | Written fixture or scenario | Acceptance evidence |
|---|---|---|
| VALIDATION-0424 | TEST-0424 `test-sam-control-framing` and `tests/interop/sam-version-probe.pl` | Preserve CTest and the probe TSV. Both isolated bridges must independently match each expected reply. |
| VALIDATION-0425 | TEST-0425 `test-netdb-dsrm-correlation` | Preserve queue and cap assertions. Observe the timer and next-reply drains separately with and without tunnels in an isolated topology. |
| VALIDATION-0426 | TEST-0426 `test-torrents-magnet` and `TorrentControlTest` | Preserve CTest and JUnit. Compare decoded topics in both clients, verify cancellation before discovery and cross-import a synthetic magnet in Java. |
| VALIDATION-0427 | TEST-0427 `test-torrents-requests` | Confirm priority before rarity and exhaustion after three leases. Separately measure allocations and selection time against the baseline under matched loads. |
| VALIDATION-0428 | TEST-0428 test-su3-bounds and test-transports-prestart-send | A failed family scan must prevent startup with named families. Verify cold start and disabled restart. |
| VALIDATION-0429 | TEST-0429 tunnelpool reuse, SAM stream and I2CP session lifecycle | Check both path orders, conflicting subsessions and valid retries. |
| VALIDATION-0430 | TEST-0430 `validation.yml` `perl_style` lane | Require Perl::Critic and Test::More, including approval mutations, malformed evidence, the split branding/packaging/probe/Snark expressions and the tar/shellcheck fixture mutations. Keep findings and exact file inventory. |
| VALIDATION-0431 | TEST-0431 `debian-derivatives.yml` Debian and Devuan lanes | Preserve unstable resolver logs, `build-deps.log`, Lintian, package installation and smoke results. External `perl-openssl-abi-3` absence remains an environment blocker. |
| VALIDATION-0432 | TEST-0432 `validation.yml` and `crypto-tsan.yml` sanitizer lanes | Keep ASan, UBSan, combined ASan/UBSan, standalone LSan and TSan reports separate. Stress concurrent transport timers, selection and failed starts; confirm every mandatory worker case ran. |
| VALIDATION-0433 | TEST-0433 `agent-maintenance.yml` and `validation.yml` | Review navigation, installed links, knowledge tracking and source contracts at the final SHA, including the OpenPGP guide entry and pending-validation schema. |
| VALIDATION-0434 | TEST-0434 isolated Java/native Snark driver and [snark.tsv](../../../tests/interop/scenarios/snark.tsv) | Per [scenarios/README](../../../tests/interop/scenarios/README.md), the driver prepares TEST-4701–4704, 4706–4708, 4711, 4713, 4717 and 4723, with open parts noted for 4706–4708, 4711, 4717 and 4723. Explicitly open: TEST-4705, 4709–4710, 4712, 4714–4716, 4718–4722 and 4724–4726 (mixed swarm, DHT/PEX/trackerless discovery, priorities, selective download, pause/resume, integrity, social features, Android SAF download/seeding, Base32/legacy/S magnets). Require verified bytes, negative controls and separate Android device SAF evidence; every TSV row remains `NOT_EXECUTED`. |
| VALIDATION-0435 | TEST-0435 Go lock and embedded lifecycle fixtures plus Linux floor plan cgo link | Require both GCC and Clang PIE links, C_RunPeerTest, per-case JSON verdicts and no secret or missing router.info in logs. |
| VALIDATION-0436 | TEST-0436 daemon-recovery.pl and router static-key fixture | Observe contested startup, failed lock rollback, retained ownership through drain and clean reacquisition without damaging existing state. |
| VALIDATION-0437 | TEST-0437 test-ssu2-proxy-lifecycle and test-ssu2-socket-lifecycle | Require both lifecycle fixtures, RouterInfo refresh, controlled proxy refusal, dual-stack handling and no direct packets after disconnect. |
| VALIDATION-0438 | TEST-0438 test-netdb-dsrm-correlation, test-netdb-clove-origin and garlic fixtures | Check referral permissions, recipient garlic envelope selection, direct-garlic sender binding and non-floodfill go-away RouterInfo replies in an isolated topology with and without tunnels. |
| VALIDATION-0439 | TEST-0439 Android adaptive views on API 29 and current | Exercise book, tabletop, multi-window, hinge, large-font, RTL and 200 percent layouts. Check the autostart row before and after configuration load and on a failed load. |
| VALIDATION-0440 | TEST-0440 Android IRC, mail and SAF instrumentation | Run IrcWireTest, IrcPresentationTest, IrcFragmentTest, IrcIsolatedServiceTest, MailProtocolTest and SAF tests on API 29 arm64-v8a and x86_64. Exercise revoked grants, isolated service death and overlapping private views. |
| VALIDATION-0441 | TEST-0441 TUI console, line editor, navigation, workspace, PTY and IPC regression fixtures | Reject unknown fields per administrative verb and exercise stale, duplicate and partial frames on Linux ncursesw and Win32. |
| VALIDATION-0442 | TEST-0442 desktop shell and localization fixtures | Verify service and desktop stop races, Unicode labels, taskbar identity and four translations for new status, transfer and diagnostics strings on Windows MSVC/MSYS2 and Linux. |
| VALIDATION-0443 | TEST-0443 streaming registration, limit action, destination packets, SAM stream, I2CP delivery status and datagram version dispatch | Verify pre-registered listener start, ACK generations, blinded UTC rollover, retention release and both isolated Java peer directions. |
| VALIDATION-0444 | TEST-0444 netDb clove origin, DSRM correlation, store/lookup hardening, I2NP dispatch policy and garlic clove policy | Observe go-away RouterInfo on direct store and lookup replies and direct-garlic sender binding against Java on Linux OpenSSL 3/4 and OpenBSD. |
| VALIDATION-0445 | TEST-0445 worker identity, credential, storage, log, IPC, I2PControl and FreeBSD Capsicum fixtures | Run as non-root across Linux, OpenBSD, FreeBSD and Windows. Verify log path rejection of dot components and Windows fail-closed role refusal. |
| VALIDATION-0446 | TEST-0446 addressbook persistence, secure bytes, static keys, update race, SSU2 control/socket and log lifecycle | Exercise malformed decimal fields, interrupted persistence and concurrent paths under ASan/UBSan/TSan/LSan. |
| VALIDATION-0447 | TEST-0447 mail, workspace, IMAP, PGP/MIME, PGP worker, OpenPGP and IRC fixtures | Exercise PGP/MIME shared part budget, provider absence, terminal OTR flows and packaging/init checks on Linux and OpenBSD. |
| VALIDATION-0448 | TEST-0448 Unix port inventory, ELF hardening, torrents and CI contracts | Run the selected Unix inventory including new TUI tests with the hidden-file-preserving source archive. Verify ELF hardening, torrent grant/DHT/PEX/peer exchange, workflow approval guards and absent automatic triggers. |
| VALIDATION-0449 | TEST-0449 SSU2, tunnel-pool, destination start/rollback, netDb go-away/store, garlic-clove and SAM bridge startup | Verify nested-garlic rejection is intentional and go-away follows accepted DatabaseStore parsing. Retain provider-failure cases on Linux OpenSSL 3/4 and OpenBSD. |
| VALIDATION-0450 | TEST-0450 privsep log traversal, Linux Admin profile, Windows supervisor/IPC/isolation and OpenBSD imsg fixtures | Confirm unsupported Windows roles are refused before profile/process creation and ancestor handles are released. |
| VALIDATION-0451 | TEST-0451 TUI accepted/error/foreign-field/unknown-key/service-running and Android JVM/device autostart fixtures | Verify marker reads never occur on the UI thread and timeout-accepted receipts omit applied-state fields. |
| VALIDATION-0452 | TEST-0452 tracker variance, `LoadingSettingsTransferGate`, upload queue-full CHOKE/reject, RPC table/UTF-8/downloadDir/error ordering and tracker stats | Exercise tracker stats before first announce and live tracker/peer exchange separately on Linux and Unix ports. |
| VALIDATION-4501 | TEST-4501 mail provider reports and packages | Compare the [mail provider reports](../ci/VALIDATION-MATRIX.md#build-and-test-lanes) with actual GPGME, GnuPG and package versions. Require non-root cases and plain-mail checks independently. |
| VALIDATION-4504 | TEST-4504 Windows optional mail/IRC and experimental-boundary lane | Compile `i2pd-mail`/`i2pd-irc` with MSVC/MSYS2 and run the named platform, pipe, mail, PGP/MIME and IRC tests; exercise private DACL/reparse/hard-link/Unicode negatives, eight-client pipe concurrency, console resize/paste, dynamic same-UCRT OTR and GPGME 2.3.1+ provider lanes with DLL/license closure and no secret diagnostics. Windows OpenPGP stays in-process; ReactOS/FreeDOS remain unvalidated. |
| VALIDATION-4505 | TEST-4505 REG-0453 through REG-0455 compile/warning, POSIX private-directory and Android setup cases | Compile all supported targets with `warnings_as_errors`, inspect first-party diagnostics, run `test-application-platform`/`test-tui-ipc-regression`/Windows optional clients and providers, exercise POSIX `CreateConfirmed`/private-directory creation without residue, and exercise Android SetupFragment stopped-completion resume, rotation, autostart read/save failures and bundled tunnel/generation contracts. |
| VALIDATION-4506 | TEST-4506 REG-0456 through REG-0461 cumulative optional clients, RPC, resolution, Android, Nix and Snark harness cases | Run `test-mail-workspace`, `test-torrents-rpc`, `test-bob-command`, `test-sam-stream-lifecycle`, `test-irc-{otr,session,workspace}`, i18n/locale/legal checks, Android Settings autostart failure/night-mode checks, NixOS exit-75 restart/hardening, Arch/Artix metadata, documentation/link checks and Snark `JJ/JN/NJ/NN` fresh-receiver/stale-peer-drain trials as applicable. Exercise contacts, draft/stage recovery, SMP, IRCv3 and RPC ordering with no secret diagnostics. |
| VALIDATION-4507 | TEST-4507 REG-0462 through REG-0464 security/isolation/privacy/packaging hardening | Run the Linux/OpenBSD/FreeBSD/Windows/Android isolation and privacy fixtures, ASan/TSan SAM/BOB/OTR checks, proxy numeric-form/auth tests, Sybil/mail recovery and log-redaction checks, hardened static/Docker/Homebrew/Guix builds, Devuan SysV directory checks and enforcing SELinux/AppArmor host checks; verify no full local paths or secret values in logs/artifacts. |
| VALIDATION-4508 | TEST-4508 REG-0465 through REG-0480 independent static audit follow-up | Run torrent RPC/comments/DHT/limits/verification/SAF, SAM pipelined resolution, proxy canonical IPv6/bracket, SSU2, LeaseSet2, NTCP2/hidden lookup, OTR/Session, directory-sync, TUI/i18n, Android UI/a11y/SAF/strong-permission, OpenBSD minimal stdio/O_PATH/imsg, packaging/MSYS2/Windows-contract and upstream-ledger checks; preserve manual approval guards, four locales, no full local paths/secrets and all unexecuted statuses. |
| VALIDATION-4509 | TEST-4509 REG-0481 through REG-0484 mail/IRC modernization and OTR/OpenPGP/UI/CMake/docs synchronization | Run `test-mail*`, `test-irc-*` including independent OTRv3, `test-i2ptunnel-stop`, `test-application-platform`, Android JVM/instrumented mail/IRC/locale suites, `check-build-system.cmake`, `check-packaging.cmake`, `check-workflows.pl` and i18n/locale checks; exercise safe HTML/RFC 2231/PGP security leaves, SMTP PLAIN/251/252, empty messages, queued IRC transitions/new IRCv3 caps, OTR poll/SMP/nick/reconnect with no plaintext fallback, OpenBSD `closefrom`, Windows cancellation cleansing, mixed synthetic scenarios and four locale UI without claiming live service or device evidence. |

## Pending mixed-role and migration scenarios

These rows are explicit pending observations, not executed results. Keep them
separate from local CTest fixtures and from the historical 4.2.0 evidence.
Every row is `NOT_EXECUTED` and `AWAITING_SUPERVISOR_APPROVAL`.

| Scenario | Related register / evidence | Acceptance evidence |
|---|---|---|
| Parser/protocol fixtures: SAM 3.3, MetaLeaseSet, DLM `0x12`, DSRM sender binding, tunnel-build windows, I2CP BlindingInfo, Datagram2/3 | VALIDATION-0443/0444, FIXTURES, [interoperability validation](../../../docs/interoperability/validation.md#current-target-and-fixture-statuses) | Re-derive/capture fixtures for `i2p-2.14.1` where required and run differential/native scenarios; DLM `0x12` remains a `known_gap` (Java accepts the form, native fails closed because the proposal-154 derived KDF is absent). The historical 2.13.0 corpus is not current validation. |
| Transports: NTCP2/SSU2 role swap, proxy association and SSU2 relay | PROTO-4501, VALIDATION-0437, FIXTURES §4 | Run Java and native in both initiator/responder roles; exercise numeric IPv4/IPv6 proxies, controlled refusal, relay `ver=2`, path challenge, restart with pending timers and no direct packets after disconnect. |
| netDb: floodfill role swap, LeaseSet publication/lookup, tunnel renewal and go-away | PROTO-4502, PROTO-4503, VALIDATION-0438/0444 | Observe direct and tunneled router/LeaseSet lookups and stores with both floodfill implementations; verify freshness, replacement, go-away RouterInfo on applicable direct replies, withdrawal of one tunnel direction and renewal after replacement. |
| SAM FORWARD/ACCEPT/RAW and Datagram2/3 | PROTO-4504, INTEROP-0439, VALIDATION-0443, FIXTURES §6–8 | Compare Java and native SAM 3.2/3.3 sessions, FORWARD/ACCEPT/RAW framing and subsession add/remove; exercise Datagram2 offline/options and Datagram3 first contact without a cached LeaseSet, with closure, bounds and sender identity recorded. |
| I2CP HostLookup and BlindingInfo | PROTO-4504, PRIV-4503, VALIDATION-0443/4507, FIXTURES §8 | Exercise HostLookup types 2/3/4 and BlindingInfo type 42 (hash/destination/key/host, auth DH/PSK/secret), request timeout/cancellation, UTC rollover, authenticated grant scope and Java comparison; typed hash vectors alone do not count. |
| Android device mixed-peer and SAF recovery | AND-4502, FEAT-0442, VALIDATION-0439/0440/4507 | On API 29 and current devices use mixed Java/native peers and a real test document provider; exercise revoked/restored grants, provider failure, rotation/resizing/backgrounding and SAF download/seeding recovery without internal fallback. |
| Native/Java migration: keys, configuration, metainfo and resume | APP-4501, SNARK-4501, VALIDATION-0434, formats.md | Backup and restore identities/configuration/torrent metainfo and resume state on synthetic fixtures; verify no blind copy of private state between native and Java, no silent key rotation and no destination change. Compatibility is pending until tested in both directions. |

## Known parity gaps (not validation passes)

| Area | Gap |
|---|---|
| Android optional mail client | Tunnel profiles use transient keys; drafts, attachments and mailbox details are session-only with no persistent mail cache or Sent folder, and the screen handles one account at a time without background polling. No device validation is claimed. |
| Android optional IRC client | No OTR provider, multi-network or background session; direct messages are off initially; NickServ/ChanServ credential commands remain blocked. No Android OTR/multi-network/background validation is claimed. |
| Native/Java migration | There is no automatic native/Java key, configuration, metainfo or resume import; migration requires backup and explicit test coverage and is listed as a pending scenario above. |

See the [campaign matrix](../ci/VALIDATION-MATRIX.md) for wider dependencies,
the [pending rows](../ci/PENDING-VALIDATIONS.md) for current cases and the
[interoperability validation guide](../../../docs/interoperability/validation.md) for
historical corpus versus current target evidence.

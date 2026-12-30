<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Diagnosing build and test regressions

## December 30, 2026 compile/warning and Android setup follow-up

These corrections were made after local `9384257dc` without a build, test,
workflow or project-script run. All are **STATICALLY_CORRECTED** and await
the authorized manual campaign.

| ID | Evidence and scope | Cause and correction | Regression |
|---|---|---|---|
| REG-0453 | STATICALLY_CONFIRMED compile/warning blockers | Windows optional OpenPGP used `std::condition_variable` with the stop-token `wait_for` overload reserved for `condition_variable_any`; `test-application-platform` placed a brace-comma inside `assert`; Windows credential store aliases shadowed Windows SDK macro names; Windows console argument parsing used unqualified `wcslen`; MSYS2/MSVC portability uses `std::intptr_t`; `WindowsSupervisor.h` now includes `<tuple>` directly. `test-tui-ipc-regression` now compiles `applications/PrivateStorage.cpp` because `RouteGuard` calls `IsAbsoluteLocalPath`. | Build `test-application-platform`, Windows optional clients/providers, and `test-tui-ipc-regression` under `warnings_as_errors`; inspect first diagnostics. |
| REG-0454 | STATICALLY_CONFIRMED POSIX private-directory creation | `PrivateDirectory::Open(..., create=true)` called `fsync()` on an `O_PATH` traversal descriptor, returning `EBADF` and leaving the newly created leaf while `CreateConfirmed` failed. The parent directory is now reopened read-only for `fsync()` and closed with the result checked. | Run `test-application-platform` and OTR `CreateConfirmed`; verify fresh creation, existing reopen, and no residue on failure. |
| REG-0455 | STATICALLY_CONFIRMED Android setup lifecycle | Deferred setup completion posted from `onResume()` now runs after the resume transaction through `mainHandler`, rechecks lifecycle/state and clears `pendingCompletion` only when `MainActivity.completeSetup()` accepts it. Worker exceptions and executor rejection in setup autostart read/save paths now recover with localized failure feedback; pending flags survive recreation; static guard checks every bundled `tunnels.d/*.conf` and the exact autostart generation capture. | Run Android unit/device setup flows, rotation, stopped-completion resume, autostart read/save failure paths and `check-android-dialog-authority.cmake`. |

## December 30, 2026 static review follow-up

All corrections below are **STATICALLY_CORRECTED** and require the
corresponding [pending validation](ci/PENDING-VALIDATIONS.md).

| ID | Evidence and scope | Cause and correction | Regression |
|---|---|---|---|
| REG-0439 | STATICALLY_CONFIRMED destination lifecycle | A listener created before `ClientDestination::Start()` made `Start()` return early, skipping LeaseSet publication and port listener start. A separate lifecycle flag now starts every registered listener once and still stays idempotent on repeat calls. | TEST_PREPARED in `test-streaming-registration` `CheckPreRegisteredStart`. |
| REG-0440 | STATICALLY_CONFIRMED address-book origin sidecar | `LoadAddressSources()` rejected a valid final line without a trailing newline, disabling the whole address book. A missing newline now terminates the last line instead of the file. | TEST_PREPARED in `test-addressbook-persistence`. |
| REG-0441 | STATICALLY_CONFIRMED direct-garlic netDb authority and go-away RouterInfo | Cloves of directly received garlic lost the authenticated outer sender, so non-floodfill lookups and DSRMs were queued then dropped; the worktree had also removed the non-floodfill go-away RouterInfo. Direct garlic now propagates its outer peer and transport, tunnel garlic does not, and non-floodfill store acknowledgements and search replies restore the Java go-away behavior. | TEST_PREPARED in `test-i2np-dispatch-policy`, `test-netdb-dsrm-correlation` and `test-netdb-store-lookup-hardening`. |
| REG-0442 | STATICALLY_CONFIRMED SSU2 and tunnel-test randomness failure | Several SSU2 Retry, PeerTest, HolePunch and constructor paths and `TunnelPool::TestTunnels` allowed CSPRNG exceptions to escape a handler or abort a received batch. Each path now fails closed, and batch processing isolates one failed packet. | TEST_PREPARED in the existing SSU2 and tunnel fixtures; provider-failure cases remain to run with restricted crypto. |
| REG-0443 | STATICALLY_CONFIRMED TUI receipt validation | `ClientDisposition` accepted fields from unrelated administrative verbs. Each verb now accepts only its own field set; foreign fields return `Unknown`. | TEST_PREPARED in `test-tui-console`. |
| REG-0444 | STATICALLY_CONFIRMED Android autostart row | The configuration-loading lock disabled the local autostart row and could leave it disabled after a load failure. The marker-backed row now binds independently before configuration loading and survives load failure. | Device/JVM cases listed in VALIDATION-0439; `SettingsAppearanceTest` remains pending. |
| REG-0445 | STATICALLY_CONFIRMED PGP/MIME part budget | A protected PGP/MIME content subtree used a separate part budget, allowing up to 34 parsed parts against the documented 32-part tree limit. The signature leaf is reserved in the shared budget and the content tree uses that same counter. | TEST_PREPARED in `test-mail-pgp-mime` `SignedInput`. |
| REG-0446 | STATICALLY_CONFIRMED Perl::Critic source findings | New scripts and interop probes introduced regular expressions above the profile's complexity threshold. Branding, packaging inventory, proxy probe and Snark exchange expressions were split into shorter pieces without changing matching. | TEST_PREPARED; run the Perl quality lane in VALIDATION-0430. |
| REG-0447 | STATICALLY_CONFIRMED Unix port and CI inventories | The Unix port archive omitted hidden files, `linux-worker-tests.sh` was absent from shell syntax/checker inventories, and the port verdict inventory omitted new TUI tests. The archive now includes hidden files except `.git`; the script and tests are registered. | WORKFLOW_PREPARED; VALIDATION-0448 and CI-4502. |
| REG-0448 | STATICALLY_CONFIRMED Windows private input, log worker paths and tracker admission | Direct-leaf reads on Windows did not pin the data directory; the log worker accepted `..` components; a missing tracker datagram receiver silently skipped failure accounting. All three now fail closed or retain retry state. | TEST_PREPARED; provider/platform cases remain pending. |

## December 30, 2026 second static pass (uncommitted on 13b3a4b64)

These corrections were made after the `13b3a4b64` baseline without a commit,
build, test, workflow or project-script run. All are **STATICALLY_CORRECTED**.

| ID | Evidence and scope | Cause and correction | Regression |
|---|---|---|---|
| REG-0449 | STATICALLY_CONFIRMED core lifecycle, netDb and garlic hardening | `TunnelPool::TestTunnels` covered only randomness generation while test-message/ECIES/header helpers could also draw hidden random IDs; the whole test construction now shares the fail-closed boundary. The final SSU2 `FlushData()` is isolated like per-packet handling. `ClientDestination::Start()` now rolls back started listeners and LeaseSet state on partial failure. Non-floodfill DatabaseStore go-away is sent only after structural entry parsing, never from a hidden router or our own key. Nested garlic cloves (type 11) are rejected before allocation as documented upstream hardening diverging from Java and recorded in `known-differences.md`. `O_NOCTTY` guards cover the changed open sites. SAM logs its actual bound TCP endpoint after port-0 resolution. | TEST_PREPARED: nested-garlic guard and SAM bound-endpoint log pinned in `check-control-security.cmake`; existing SSU2, tunnel-pool, destination and netDb fixtures need extension for the new boundaries and provider failure cases. No dynamic run yet. |
| REG-0450 | STATICALLY_CONFIRMED privilege separation and platform confinement | Windows private reads now retain every ancestor directory handle, not only the final one. Worker spawn and supervisor require an absolute executable path without NUL/device ambiguity; policy-only Network/Crypto/Admin roles refuse before AppContainer, pipe or process creation; accepted pipes must match AppContainer LPAC status and reject SID-lookup failures; AppContainer grants refuse reparse points. Linux `Admin` restricts filesystem reads; OpenBSD imsg payload is cleansed on every exit; `arc4random_buf` covers Apple and NetBSD. LogWorker `..` traversal regression added. | TEST_PREPARED in `test-privsep-windows-supervisor` (unsupported role refusal), `test-privsep-linux-sandbox` (Admin profile) and `test-privsep-log` (traversal); behavioral cases for reparse/absolute/LPAC/SID remain to be added. Native platform runs remain pending. |
| REG-0451 | STATICALLY_CONFIRMED TUI receipts and Android autostart | `ClientDisposition` now validates accepted and error receipts, rejects unknown keys and foreign fields per verb, checks accepted service/running tokens, and covers all terminal outcome actions (`sybil-run`, `tunnel-set`, etc.). Android autostart reads its marker on `CONFIG_IO` with a separate read generation instead of blocking the UI thread; the server omits synthetic applied-state fields from timeout-accepted receipts. Compile-free Android source contract pins the off-thread read and fencing. | TEST_PREPARED in `test-tui-console` and `check-android-dialog-authority.cmake`; device cases remain pending. |
| REG-0452 | STATICALLY_CONFIRMED torrents, tracker and RPC behavior | Tracker `lastUpdateTime` starts at 0 so never-announced trackers are not reported as successful; RPC `lastAnnounceResult` stays empty with `lastAnnounceSucceeded=false` until a real response. Initial announce jitter scales in 50-torrent batches, and a full upload queue sends Fast reject then revokes the slot with `SetUploadAllowed(false)`/CHOKE. `torrent-get` table format emits one stable header column per requested field and rows keep column alignment. JSON paths use UTF-8 conversion and `downloadDir` reports the torrents directory; RPC docs match the bounded ID parser and error ordering. RPC/facade start, stop and reannounce now gate valid torrents on the admin settings load finishing, preventing a pending disk load from being overwritten by defaults or announcing before pause policy loads. | TEST_PREPARED in `test-torrents-tracker-dispatch` (initial variance), `test-torrents-admission` (`LoadingSettingsTransferGate`); RPC table/UTF-8/tracker-stats/queue-full CHOKE fixtures remain to be added. Live tracker/peer checks remain pending. |

## December 30, 2026 follow-up

The local review began at `f22e36ff6`. Historical Linux logs below come
from `6a67a2fbd`. Each correction is STATICALLY_CORRECTED and needs the
corresponding [pending validation](ci/PENDING-VALIDATIONS.md).

| ID | Evidence | Cause and correction | Regression |
|---|---|---|---|
| REG-0435 | HISTORICALLY_CONFIRMED warning in [GCC 13](https://github.com/daviduhden/openi2pd/actions/runs/52628963199/job/162862163599) and linker warnings there and in [Clang 17](https://github.com/daviduhden/openi2pd/actions/runs/52628963199/job/162862163623) | The generated api_wrap.cxx read Go string storage as char**. The PIE link also reported a read-only relocation in .gopclntab and DT_TEXTREL. c194956a9 marshals each argument into C storage. d30d7b8ac requests PIE from Go and rejects text relocations. | TEST_PREPARED in 692bdec29 and e8a57a1c9. Preserve every case in the JSONL artifact. |
| REG-0436 | STATICALLY_CONFIRMED daemon and embedded startup | FS cleanup preceded daemon exclusion. Embedded callers could bypass the lock, ignore explicit configuration or exit the host. f3e089a77 and 9815f35c7 return failures. 144037b82 moves exclusion before directory traversal and retains it through drain. | TEST_PREPARED in daemon-recovery.pl and lock_linux_test.go. |
| REG-0437 | STATICALLY_CONFIRMED SSU2.cpp and RouterContext.cpp | A fixed IPv4 reply read ignored IPv6. Independent socket and relay changes let completions cross associations. cca155ee9 and 6fc85ece1 align publication, reply framing, source checks, shutdown ordering and delayed retry. | TEST_PREPARED in test-ssu2-proxy-lifecycle and test-ssu2-socket-lifecycle. |
| REG-0438 | STATICALLY_CONFIRMED follow-up to REG-0427 | A subsequent referral or lost tunnel pair could relax routing. 812d79e4b preserves restrictions and selects the recipient's garlic envelope. 411b53baa cleans up temporary material on failure too. | TEST_PREPARED in test-netdb-dsrm-correlation. Mixed traffic remains unverified. |

| Symptom | First evidence to collect | Next comparison |
|---|---|---|
| Configuration stops | First failed required probe and selected headers | Compare provider family, imported targets and cached paths in a clean build directory. |
| Compilation fails on one platform | First diagnostic and full target command | Check direct includes, feature macros and SDK names against successful jobs. |
| MSVC reports C2220 | Locate the accompanying warning in the same translation unit. | For C4456 compare nested names with enclosing variables, including test inputs and their serialized forms. |
| Mixed HTTP request times out | Check which side received the Streaming SYN and whether the reply LeaseSet arrived. | Inspect the Java destination key field width during signature verification and reply bundling for unpublished clients. |
| Private input generation fails to compile | Compare the decoded record with the reader result in `privsep/Protocol.h`. | The reader wraps the integer. The decoded record already stores its value. Inspect the inner build log for the same error in Fedora mock. |
| Installed consumer fails to link | Installed package config and link line | Compare static library order and transitive dependencies with the producer. |
| A test hangs or crashes | JUnit, last completed operation and symbolized stack | Trace pending callbacks, timers and shutdown ordering. A timeout alone cannot identify the cause. |
| Package loses a file | Staged install manifest and archive listing | Compare component selection, destination prefix and package split. |
| Upgrade appears to lose settings | Check the version pair, startup marker and applied bandwidth in each isolated run. | Separate changed file bytes from a configuration path or precedence change. Keep keys and private logs out of artifacts. |
| Homebrew verification exits 132 | ARM64 job 161093812265 stopped at `i2pd --version` on Neoverse-V3. | Compare the compiler target, CPU features and loaded libraries. A repeat under a debugger may stop on a handled feature probe. Check the original exit independently. |

Keep the exact revision and toolchain with each report. Add a focused
regression and repeat the failing configuration and its successful siblings.
Consult the [test guide](testing.md) and [CI matrix](ci/VALIDATION-MATRIX.md).

## REG-423 — Follow-up on `b2aa4621b`

The last complete [Linux](https://github.com/daviduhden/openi2pd/actions/runs/52106753730)
and [Windows](https://github.com/daviduhden/openi2pd/actions/runs/52106757263)
runs before these failures used `221e16ef0`. All five changes below await CI.

| Classification | Diagnosis and scope | Fix and regression coverage |
|---|---|---|
| [Linux](https://github.com/daviduhden/openi2pd/actions/runs/52615788069), confirmed by CI | After the switch to a module package in `96f1e1a6c`, Go stopped on Git status 128 before linking with GCC 13 and Clang 17. The underlying Git error is unknown. Both JUnit reports recorded 325 cases, zero failures and eight skips. The eight cases passed without privileges on each compiler. | `5651ae5bc` omits VCS stamping only for the disposable probe in build-linux.yml. Verify floor-source.sha and the external C_RunPeerTest link. maintenance-checkers.t removes flags and evidence in separate fixtures. |
| [Windows](https://github.com/daviduhden/openi2pd/actions/runs/52615803850), confirmed by CI | After `7efcdfc3e`, mandoc warned about FILES following EXAMPLES in man/openi2pd-tools.1. CHM generation stopped before verification. MSVC passed and MSYS2 was skipped. | `4b86b9b0f` restores conventional order and checks all four manuals in tests/check-packaging.cmake. Require CHM verification and the dependent Clang64 job. |
| SSU2, confirmed by source review | The caller of Stop could cancel six timers while the service thread rearmed them. No observed crash is attributed to this race. | `ebc326467` serializes timer operations in libi2pd/SSU2.cpp and binds waits to one run in SSU2.h. Exercise stale completions in test-ssu2-socket-lifecycle and repeat under TSan. |
| Android reads, confirmed by source review | Invalid counts could terminate attachments early or reach copies and counters unchecked. | `3abc0ea92` checks each chunk in MailMessage, TorrentDocumentReader, TorrentSafCreator and RouterConfigStore. Exercise malformed counts after valid data and beyond the requested chunk in JVM tests. |
| Android startup, confirmed by source review | DaemonWrapper could mark partial extraction complete or accept a substring version. | `e38ae515c` installs bundled files through temporary siblings and writes the marker last. BundledAssetsTest covers interruption, retry, edited defaults, symbolic links and stalled input. Check internal and app-specific external storage on API 29. The full certificate tree is not replaced atomically. |

### REG-422 evidence on `b2aa4621b`

[Agent checks](https://github.com/daviduhden/openi2pd/actions/runs/52615771816)
and [OpenBSD](https://github.com/daviduhden/openi2pd/actions/runs/52615777149)
passed. [Validation](https://github.com/daviduhden/openi2pd/actions/runs/52615782981)
passed the Perl, sanitizer and bounded fuzz jobs. Linux ran the terminal,
I2PControl JSON and control security cases successfully before the cgo
step. [CodeQL](https://github.com/daviduhden/openi2pd/actions/runs/52615747287)
extracted tests/cgo/main.go without the old relative import error. Its
Go extractor ignored the Android certificate symlink. The successful
[Android run](https://github.com/daviduhden/openi2pd/actions/runs/52615810088)
still reported the external protobuf Unsafe warning.

## REG-422 — December 29 review

The last common successful manual revision was `221e16ef0`, including
[agent checks](https://github.com/daviduhden/openi2pd/actions/runs/52106760572),
[OpenBSD](https://github.com/daviduhden/openi2pd/actions/runs/52106753825) and
[Linux](https://github.com/daviduhden/openi2pd/actions/runs/52106753730).
Results below refer to `be9787c1b` unless noted. See REG-423 for retest results.
The fixes are `528ba7136` (policy and source checks), `96f1e1a6c`
(Go), `f447b22a4` (I2PControl), `4b1470298` (terminal) and
`287fcd074` (navigation).

| Evidence and classification | Cause and correction | Required verification |
|---|---|---|
| [Agent Knowledge Validation](https://github.com/daviduhden/openi2pd/actions/runs/52599269099), CI failure | Moving guidance in `a477abb95` left three required phrases outside the scope of AK002. Restored them in AGENTS.md. | Check both validator scopes and the skills, workflow, navigation and packaging steps skipped after AK002. |
| [OpenBSD 8.0](https://github.com/daviduhden/openi2pd/actions/runs/52599264052), CI failure | CTest 291 stopped at the wrapped Sybil blocklist write after `b4a956689`. The artifact call remained intact. The same issue in the later netDb lookup check is confirmed by source review. | Run control-security-static with wrapped and reordered argument fixtures, then stage the install and port recipe. The native and POSIX Make builds passed before this correction. |
| [CodeQL](https://github.com/daviduhden/openi2pd/actions/runs/52599224315), CI warning also [present on the baseline](https://github.com/daviduhden/openi2pd/actions/runs/52106730340) | The Go extractor rejected the relative import in tests/cgo/main.go despite successful workflow status. Added a root module and used its import path in the offline Linux link check. | Inspect package extraction and independently link with GCC 13 and Clang 17 using linux_floor_toolchains. |
| I2PControl, static finding | The HTTP reader accepted signed lengths through stoull and ignored transfer coding. I2PControlHandlers.h now requires a single bounded decimal length. | Run test-i2pcontrol-json and socket tests with complete and fragmented requests. |
| Terminal, static finding | End could leave INT_MAX pending while a small window prevented drawing. Help and Torrent Details then incremented it. Terminal.h now saturates forward movement. | Build test-tui-terminal and repeat End, Down and Page Down across resize on ncursesw and Win32. |
| Navigation, static finding | Adjacent Perl map expressions in check-doc-nav.pl mixed HTML and Markdown diagnostics. The summary counted unlisted pages instead of exceptions. | Run maintenance-checkers.t with HTML and both listed and unlisted exceptions. |
| External warnings on `221e16ef0` | [Android](https://github.com/daviduhden/openi2pd/actions/runs/52106757267) reported protobuf-java 3.25.5 use of Unsafe. Linux reported Java reference deprecations and Landlock ABI 8 restrictions. | Track dependency and runner changes. Leave diagnostics enabled. |

## Regression history after 4.2.0

The [release matrix](releases/4.2.0.md#release-evidence) records the last
full run on `083c2f235`. Subsequent formula jobs used the published archive.
The fixes below need fresh results on the revision containing them.

| Evidence | Diagnosis and scope | Disposition |
|---|---|---|
| [Windows](https://github.com/daviduhden/openi2pd/actions/runs/52041400803) at `132220039` | MSVC C4456 became C2220 in the Sybil fixture. The MSVC test step was skipped. | Reused the serialized hash in `e8cdc37e0`. [Windows passed](https://github.com/daviduhden/openi2pd/actions/runs/52054829478) on the release revision. |
| [Android](https://github.com/daviduhden/openi2pd/actions/runs/52034480355) at `4c6e7f2b8` | Javadoc rejected a return tag attached to the wrong SAF declaration. | Moved the documentation in `6d211cecf`. [Android passed](https://github.com/daviduhden/openi2pd/actions/runs/52054829465) on the release revision. |
| [ARM64](https://github.com/daviduhden/openi2pd/actions/runs/52098542105) at `c22cd11dc` and [style](https://github.com/daviduhden/openi2pd/actions/runs/52099202757) at `544c2f298` | Exit 132 on Neoverse-V3. Homebrew subsequently rejected the runtime CPU detection setting. | Baseline ARMv8-A flags [passed](https://github.com/daviduhden/openi2pd/actions/runs/52099468814) on N2 and x86-64 at `52f4c4fcd`. V3 attribution remains open. Landlock ABI 8 limited the runner sandbox. |
| [Go extraction](https://github.com/daviduhden/openi2pd/actions/runs/52100608796/job/161100431579) at `b5e405b5a` | Missing Boost header despite overall success. The C adapter included the entire destination API and cgo referenced an obsolete wrapper archive. | `57607effb` limits the header to lifecycle declarations. Check extraction separately from the Linux SWIG link. Both pending. |

### Findings from source review

| Fix | Regression coverage pending in CI |
|---|---|
| `f71d1c890`, `92d40c7fe`, `8040ce15b` | Stored gzip skipped trailer validation and scatter lengths could wrap. Exercise damaged headers, CRC, size, optional names and truncated buffers in `test-datagram-options`. Check complete RouterInfo output in SSU2, netDb and publication handling. Verify Streaming rejects oversized packets before narrowing in `test-streaming-destination-packets`. |
| `54704998f` | The valid worker could connect first. Run `test-privsep-windows-ipc` with invalid clients connected through rejection and require successful rearming. |
| `c8cb3653f` | Canceled SAF jobs could leave unlimited queued metadata. Check saturation, rejection and recovery in `TorrentSafTaskExecutorTest`, then repeat cancellation with a stalled provider on a device. |
| `73188fde4` | The Homebrew version probe ran before the path check. Exercise empty and valid ELF path elements before launching the installed router. |

## December 29–30, 2026 review

Baseline `6a67a2fbdb7d25f0aadf25b4a0f148be5dee5824`. Every changed
path below requires new evidence. See [pending cases](ci/PENDING-VALIDATIONS.md).

| ID | Evidence and scope | Cause and correction | Regression evidence required |
|---|---|---|---|
| REG-0424 | HISTORICALLY_CONFIRMED [Perl quality](https://github.com/daviduhden/openi2pd/actions/runs/52628975072/job/162862201807) | Test::More completed but Perl::Critic rejected the long source SHA expression in tools/scripts/check-workflows.pl. Split it into literal parts in bbd3956c4. | TEST_PREPARED. Preserve provenance and guard mutations in maintenance-checkers.t and run the complete profile. |
| REG-0425 | HISTORICALLY_CONFIRMED external dependency failure on [Debian](https://github.com/daviduhden/openi2pd/actions/runs/52629030827/job/162862394130) and [Devuan](https://github.com/daviduhden/openi2pd/actions/runs/52629030827/job/162862394040) unstable | APT exited 100 before build. The devscripts chain required unavailable perl-openssl-abi-3. In contrib/ci/debian-derivative-test.sh bbd3956c4 resolves local build dependencies directly and checks them with dpkg. | REVALIDATION_REQUIRED. Other tools may still depend on the missing ABI. Retain Lintian and packaging checks. |
| REG-0426 | STATICALLY_CONFIRMED SAM numeric ordering | SAM.h padded shorter bounds. 29698eec preserves length and handles bare MAX=3. | TEST_PREPARED. Framing cases and eight real bridge comparisons in VALIDATION-0424. |
| REG-0427 | STATICALLY_CONFIRMED exploratory referrals | NetDbRequests.cpp queued only hashes and later forced direct requests. 25e8c451 keeps the original permission through both drains. | TEST_PREPARED. DSRM bounds, duplicate policy and isolated path observation. |
| REG-0428 | STATICALLY_CORRECTED CFG-TRUST | Daemon resolved names before certificate loading. The API omitted restrictions. Identity.cpp accepted short decodes. 27fece02e requires current anchors, canonical hashes and successful startup policy installation. It also serializes shared transport RNG access. | TEST_PREPARED. VALIDATION-0428 and TSan. Exercise failed startup and retry with worker logging. |
| REG-0429 | STATICALLY_CORRECTED destination admission | Destination.cpp published pools before setting restrictions. TunnelPool, SAM and I2CP could ignore incompatible neighbors or changed settings. 1966b65c, c5bea750 and e3432d75 validate construction, inheritance, sharing and renewal. | TEST_PREPARED. VALIDATION-0429 includes the eb09d762 loopback SESSION ADD rejection and retry. |

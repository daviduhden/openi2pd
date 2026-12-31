<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Diagnosing build and test regressions

## December 31, 2026 reconciliation snapshot and current dirty front

Repository state at this reconciliation: HEAD
`ccf8b97d2b2de8959c9174c1c4903334d33223b3` (1850 commits), identical to
`origin/main`. The committed series reconciled here is `de65aa36d`,
`d968bb0f3`, `aa8c42e0c`, `7cc373267`, `6a2e6d762` (TUI/terminal/Android/
branding/AppStream), `5009f5ac6` (Snark static scenario parsing),
`6de706c2a` (SEC-4503 I2PControl TLS credentials), `d3a176029` (SU3
DSA-SHA1 reseed interoperability) and `ccf8b97d2` (regression-test
namespace compile fixes). Earlier 2026-12-30 work described below as
"uncommitted on `9eea32d8d`", `13b3a4b64` or `80cc108b8` is now part of
the committed history through that series; those historical snapshots
remain labeled where they describe the state at review time.

The current worktree is a dirty, unpublished descendant of
`ccf8b97d2`; the final reconciliation snapshot has 212 paths
(211 tracked modifications plus one untracked Android test), and
concurrent docs/skills/tracking writers may still have been finishing
when that count was taken, so this remains a current lower-bound snapshot
to recheck with `git status` rather than a permanent file count. The
corrections REG-0489 through REG-0513 record that dirty front together
with the committed fixes above. No
commit, push, tag, workflow, compiler, test, validator, script or
generator ran during this reconciliation; every status below is static
and pending authorized manual CI. The only current-revision CI evidence
must be read as failure evidence, not a pass: run `52887020976` on
`ccf8b97d2` reported supervisor and install-component jobs successful,
while OpenSSL 3.x/4.x Java interop failed only `snark-interop-static` on
the old variable-name dereference bug (fixed in the dirty worktree) and
the reduced build failed `test-i2pcontrol-credential.cpp:128` on the
const `X509_NAME` compile error (fixed in the dirty worktree). Earlier
run `52883791508` failed compile errors addressed by `ccf8b97d2` and the
Snark parsing fix `5009f5ac6`. No green claim is made.

| ID | Evidence and scope | Cause and correction | Regression |
|---|---|---|---|
| REG-0489 | STATICALLY_CONFIRMED Snark static interoperability check (SNARK-4503) | `5009f5ac6` replaced regex tab parsing with explicit tab slicing for scenario rows, but the committed helper signatures still treated a variable name as a value and failed `snark-interop-static` in run `52887020976`; the dirty worktree dereferences `${${scenarios_source}}` in `snark_row_requires`/`snark_row_is`, reads `InteropIsolation.java`, and pins the new directory/gid/README checks. | Run `snark-interop-static` and `interop-static` on an authorized descendant; re-run the Snark interop job matrix after the variable dereference fix. |
| REG-0490 | STATICALLY_CONFIRMED Snark harness owner/gid/README/checker fixes (SNARK-4503) | Perl control-socket checks verified only pid/uid and ignored group ownership; Java `SnarkExchange` did not reject symlinked or group/world-accessible `lab`, `seed` and `sink` directories; the scenario README claimed a fixed 256 KiB M layout although Java-created `bundle` uses 128 KiB pieces and native-created `bundle`/M use 256 KiB. Add gid==rgid==egid check, Java `unix:uid`/`unix:mode` no-follow private-directory validation for root/seed/sink, corrected README piece-size text and static checker pins. | Run the Snark `JJ/JN/NJ/NN` Linux/OpenSSL matrix and `check-snark-interop.cmake`; verify owner/gid/mode negatives and M metadata piece sizes manually. |
| REG-0491 | STATICALLY_CONFIRMED provisioned I2PControl TLS credentials (SEC-4503; commit `6de706c2a` plus dirty test fix) | Existing I2PControl TLS leaves could be replaced or reused after a partial/mismatched/provider failure and delegated storage was not strictly read-only. Commit `6de706c2a` validates both PEM leaves before use, creates only when both are absent in direct storage with create-only private publication, fails closed on partial/foreign/linked/malformed/mismatched input, keeps delegated storage read-only, and reduces OpenBSD unveil rights for existing leaves. The dirty worktree fixes `test-i2pcontrol-credential.cpp:128` to build the test certificate subject with an owned `X509_NAME` (`X509_NAME_new`/`X509_NAME_set_subject_name`) so OpenSSL 3.x/4.x const APIs compile; run `52887020976` reduced build exposed that compile failure. | Run `test-i2pcontrol-credential` and `control-security-static` on Linux/OpenSSL 3/4, OpenBSD and Windows; exercise absent, partial, linked, foreign, malformed/mismatched and delegated read-only cases with no path/secret diagnostics. |
| REG-0492 | STATICALLY_CONFIRMED SU3 DSA-SHA1 reseed interoperability (CRY-4502; commit `d3a176029`) | Reseed SU3 verification lacked Java-compatible DSA-SHA1 certificate/signature handling. Commit `d3a176029` verifies canonical raw r\|\|s DSA-SHA1 SU3 signatures and DSA certificates with EVP APIs, preserves RSA/ECDSA/EdDSA paths, and extends the native/Java fixture with DSA acceptance, wrong-key/digest/mutation rejection and per-case cleanup. | Run `test-reseed-zip-bounds` and the Java `Su3Exchange` interop lane on Linux/OpenSSL 3/4 and OpenBSD; verify DSA acceptance/rejection alongside ECDSA cases. |
| REG-0493 | STATICALLY_CONFIRMED regression-test namespace compile fixes (TEST-4502; commit `ccf8b97d2`) | Earlier CI `52883791508` exposed compile errors in current regression tests: unqualified SSU2 token and I2NP lookup constants, direct access to private `NetDb::HandleDatabaseLookupMsg` and `BOBCommandSession::m_IsOpen`. Commit `ccf8b97d2` qualifies `i2p::transport::ShouldSendSSU2Token`, `i2p::DATABASE_LOOKUP_*`, adds the NetDb test-access lookup seam and exposes BOB session open state through the existing test accessor. | Compile and run `test-bob-command`, `test-netdb-store-lookup-hardening` and `test-ssu2-control-plane` on an authorized descendant; clean CI run on exact SHA required. |
| REG-0494 | STATICALLY_CONFIRMED clove ECIES/ElGamal delivery/expiration/allow-list/rounding (PROTO-4511) | Destination ECIES/ElGamal cloves did not preserve the enclosing tunnel origin or validated compact expiration; ROUTER cloves targeting the local router were dropped/rejected or forward-double-handled, target filters differed from Java `InboundMessageDistributor`, and compact dates used truncation instead of Java rounding/reconstruction (`seconds*1000+500`, `(expiration+500)/1000` saturation). Add thread-local clove origin/expiration scopes, local ROUTER delivery and tunnel/direct forwarding with Java's targeted-clove allow-list (reject DataMessage/DatabaseLookup/nested garlic, etc.), 20 s minimum forward lifetime, duplicate/stale checks, observer seam, and compact-second rounding helpers across garlic/I2NP writers and readers. | Run `test-garlic-clove-policy`, `test-i2np-dispatch-policy`, `test-destination-leaseset-session`, `test-eciesx25519-ratchet-session` and `test-netdb-clove-origin` on an authorized descendant; verify LOCAL/ROUTER/TUNNEL expiration, allow-list, local delivery and forwarding negatives. |
| REG-0495 | STATICALLY_CONFIRMED I2NP DatabaseLookup exclusion cap and compact dates (PROTO-4511) | LeaseSet DatabaseLookup encoding silently dropped >512 exclusions to zero, and receive decoded excluded peers without a shared fail-closed bound; compact I2NP dates used ad hoc conversions. Add shared `I2NP` compact expiration/reconstruction helpers with saturation, make encode return `nullptr` above 512 exclusions like Java `writeMessageBody`, and route decode through `ParseDatabaseLookupExcludedPeers` (0..512 hashes, no partial reset). | Run `test-i2np-dispatch-policy`, `test-netdb-lookup-wire-bounds`, `test-netdb-store-lookup-hardening` and `test-ntcp2-handshake-bounds`; verify 512/513 boundaries, truncated lists and compact rounding. |
| REG-0496 | STATICALLY_CONFIRMED AddressBook signed ordinary properties and persistence (STORE-4502) | Ordinary property-bearing host entries (including `date`/`expires`-only metadata) were parsed but ignored; Java `HostTxtParser`/Daemon verify canonical signatures over `name=dest` plus properties sorted by UTF-16 `String.compareTo`, then keep verified ordinary properties as passive model data. Add canonical `JavaStringLess` UTF-16 ordering, per-key 255-byte/per-value 4096-byte Blockfile bounds with the native 8 KiB whole-line bound, signature validation before merge/conflict, passive `Address::properties`, bounded `#prop` comment rows in `entry-sources.txt`, load pruning of malformed/stale/duplicate rows, no-index pruning without creating a file, save failure/retry semantics and clear properties on identity replacement. | Run `test-addressbook-actions`, `test-addressbook-persistence`, `test-addressbook-merge` and `test-addressbook-admin`; verify signed/unsigned/tombstone behavior, UTF-16 supplementary ordering, internal spaces, persistence retry/overflow and fallback hosts.txt behavior. |
| REG-0497 | STATICALLY_CONFIRMED Android internal-first data-directory migration (AND-4505) | Android previously duplicated external-storage data paths and had no bounded internal-first migration/validation or cross-process locking. Add `DataDirPolicy` with owner checks, bounded tree snapshots/limits, synced staging plus atomic rename, legacy external fallback only on copy failure, tombstone cleanup, cross-process file/process locking, status enum/exposed status/path, About screen worker resolution and localized status strings; move daemon/config reads behind the same lock and reject external/symlink/non-regular/foreign paths. | Build Android with Java 25 and run `RouterDataDirPolicyTest` plus existing JVM suites (`RouterConfigStoreTest`, `RouterControlCodecTest` and related); verify fresh internal, legacy migration/cleanup fallback, unsafe path rejection, locking and About/status UI on API 29/current. |
| REG-0498 | STATICALLY_CONFIRMED RouterInfo IPv4-mapped/multi-address selection and transport adapters (PROTO-4511) | RouterInfo kept only one slot per family, accepted IPv4-mapped/embedded IPv6 literals like old i2pd publications, misclassified SSU2 Yggdrasil hosts as IPv6 SSU2, and transport/session code used slot getters that could miss later same-family candidates. Add bounded candidate list/copy-on-write state, `IsEmbeddedIPv4`/`IsV4`/`IsV6` rejection, `SelectAddress` ranking by static key/remote host (/64 IPv6 or Yggdrasil subnet)/published/deterministic order, adapt NTCP2/SSU2/Transports/routerinfo CLI, exclude Yggdrasil from SSU2 transport/selection (diagnostic slot retained), and apply candidate-wide cap/introducer updates. | Run `test-routerinfo-java213-parsing`, `test-routerinfo-update-transaction`, `test-ssu2-address-negotiation`, `test-ssu2-control-plane`, `test-ntcp2-handshake-bounds` and `tools-smoke`; verify ad5c5e91 fixtures, multi-address ranking, mutations and Yggdrasil diagnostics. |
| REG-0499 | STATICALLY_CONFIRMED HTTP proxy parity and credential safety (SEC-4508) | HTTP proxy lacked fixed local `proxy.i2p` replies, returned 502 for all lookup failures, forwarded single-label clearnet names to resolvers, answered outproxy failures with 502, did not strip I2P public-suffix supercookies and retained configured proxy credentials in memory after use. Add local `proxy.i2p` `/`, `/add`, `/b32` fixed responses without lookup/mutation, Java-shaped 502/504/400 b32 status mapping, single-label clearnet refusal before resolver, 503 status/reason for no outproxy, I2P supercookie `Set-Cookie` stripping and cleansing of outproxy `user`/`pass` strings. | Run `test-http-proxy-limits`, `test-i2ptunnel-http`, `test-proxy-auth`, `test-i2pcontrol-socket` and `test-http-url`; verify local proxy paths, status codes, malformed b32, supercookie stripping and credential cleansing. |
| REG-0500 | STATICALLY_CONFIRMED Linux supervisor network namespace and cgroup environment wiring (HARDEN-4503) | Linux supervisor bootstrap still inherited the old Admin fallthrough profile, did not align pre-exec network namespace role list, had no opt-in env contract to wire delegated cgroup v2 limits into workers/supervisor, and validated cgroup paths inconsistently. Add `WorkerRoleWantsNetworkNamespace` including Supervisor, dedicated Supervisor bootstrap profile with fail-closed validation, pre-exec namespace attempt for supervisor, `ApplyLinuxConfiguredCgroupV2Limits` with all-or-none `OPENI2PD_PRIVSEP_CGROUP*` presence/format/path rules and no path/value diagnostics, cgroup application in RunWorker/supervisor after capability drop and before Landlock/seccomp, and profile-preserving admin/supervisor policy. | Run `test-privsep-linux-sandbox`, `test-privsep-worker-identity`, `test-privsep-protocol` and `test-datastorage-worker`; exercise unset/partial/valid/invalid env, non-cgroup2 mount, namespace best-effort/required and non-transactional cgroup retry semantics. |
| REG-0501 | STATICALLY_CONFIRMED TUI semantic commands/scopes/keymap/secret history (FEAT-0448) | TUI registry lacked semantic actions/scopes for torrent/service/directory/address/log panels, key hints omitted direct shortcuts, some panel keys fell through to directory/detail actions, and line-editor undo/redo/kill-ring histories persisted across field/profile boundaries or in secret fields. Add explicit semantic actions and composite scopes (`RouterOrDirectory`, `RouterOrServices`, `RouterOrConnections`), panel ownership (`AllowedInNetDbPanel`), scope/availability checks and shortcut hints, refresh through `Perform`, projection clearing/filter mark handling, and complete field/history wiping on destructor/Open/secret/stack operations while preserving public history rules. | Run `test-tui-workspace`, `test-tui-line-editor`, `test-tui-navigation`, `test-tui-console`, `test-tui-terminal` and `test-tui-pty`; verify scope availability, keymap conflicts, panel fallthrough, refresh and secret/public history isolation. |
| REG-0502 | STATICALLY_CONFIRMED I2PControl JSON-RPC and Host/ID/Null/Token parity (IPC-4505) | I2PControl lacked Java `HostCheckHandler` DNS-rebinding validation, accepted/modelled only limited JSON-RPC id types, ignored/param-type/duplicate semantics, mishandled raw JSON null versus string `"null"` passwords and emitted error/result envelopes without top-level `API`. Add bounded Host validation (localhost/IP literal, port syntax, duplicate rejection), request envelope parsing for scalar ids and params kind/null members, `FormatControlRequestId`/`MakeErrorResponse`/`MakeResultResponse` with `API:1`, required-parameter order validation, password-before-API ordering, `Token` ignored in iterated handlers, conflicting bandwidth/share-ratio rejection, admin method catalog constants and structured error messages. | Run `test-i2pcontrol-json`, `test-i2pcontrol-parity`, `test-i2pcontrol-socket`, `test-i2pcontrol-credential` and `control-security-static`; verify Host negatives, id types, params validation, null vs `"null"`, token handling and error ordering. |
| REG-0503 | STATICALLY_CONFIRMED NetDb lookup 0x12/512/ordinary-router/referral parity (PROTO-4511) | 0x12 DatabaseLookup reply key was rejected during structural parse instead of parsed as a 32-byte public key with no tags; excluded-peer decode had no shared structural helper; ordinary routers were forbidden from answering fresh cached non-floodfill RouterInfos despite Java 2.14.1; search-reply referrals used 3/16 inconsistently. Add parse-only `ECIESDerivedKey` mode with encryptable parser remaining fail-closed, `ParseDatabaseLookupExcludedPeers` and >512 receive rejection, Java 2.14.1 `ShouldAnswerCachedRouterInfo` (fresh cached RI for any role, self unconditional; hidden/route/throttle checks retained), and `NETDB_LOOKUP_MAX_ROUTERS_RETURNED=3` for exploratory/regular replies. | Run `test-netdb-store-lookup-hardening`, `test-netdb-lookup-wire-bounds`, `test-netdb-dsrm-correlation` and `test-netdb-clove-origin`; verify structural 0x12 parse vs fail-closed reply, 512/513, ordinary-router fresh/stale/self/hidden and 3-referral caps. |
| REG-0504 | STATICALLY_CONFIRMED mail POP3/SusiMail zero-byte, empty fields, full MIME wipe and display safety (MAIL-4504) | POP3/IMAP/workspace selected-message checks rejected zero-byte messages; SMTP rejected empty subject/body and mishandled empty multipart body separators; MIME `Message`/`HeaderBlock` only cleansed body/attachment data, leaving metadata/labels/headers/reply addresses readable; mailbox display validation missed U+2065/leading zero-width units; mail socket path could overlap other private paths. Allow zero-byte messages and empty subject/body with valid wire separators, add move-only full `Wipe()`/header/parameter/reply/attachment wiping on all exits, apply shared `DisplaySafe` predicate to mailbox names/quoting, and reject socket overlap. | Run `test-mail`, `test-mail-imap`, `test-mail-pgp-mime`, `test-mail-workspace` and `test-application-platform`; verify zero-byte POP3/IMAP, empty subject/body/multipart, MIME wipe, display-safe rejection and socket overlap. |
| REG-0505 | STATICALLY_CONFIRMED Streaming/Datagram sender/receiver UTF-16 ordered options and MTU bounds (PROTO-4512) | Datagram2/3 options used permissive Mapping parsing instead of Java `DataHelper.readProperties(enforceOrder=true)` UTF-16 strict order/duplicate/empty-key rules; outbound Mapping serialization used UTF-8 order; Datagram1 silently dropped nonempty options; zero-length options were exposed as non-null; Streaming SYN without MAX_PACKET_SIZE retained ratchet MTU and message-size values below 512 were rejected instead of clamped. Add `CompareUTF16`/`DecodeUTF8ToUTF16` and `MappingKeyLess` for both parse/serialize, strict complete/ordered/duplicate-free Datagram options, reject Datagram1 options, return null options for zero-length blocks, default SYN peer MTU to 1730, and clamp configured message size below 512 up to 512 while refusing >ratchet ceiling. | Run `test-datagram-options`, `test-datagram-dispatch`, `test-datagram-version-dispatch`, `test-streaming-destination-packets`, `test-streaming-packet-ownership` and `test-ntcp2-handshake-bounds`; verify UTF-16 ordering/malformed UTF-8, duplicate/empty/truncated options, SYN MTU and min/max message-size edges. |
| REG-0506 | STATICALLY_CONFIRMED docs/skills synchronization and tracking reconciliation (DOC-4505) | The UI/branding/series commits and active-agent documentation/skill updates required tracking/audit reconciliation: parity counters and TSV-history labels, new REG/VALIDATION work packages, CodeQL `state=not-configured` wording, removed `docs/ci/`/`docs/parity` path notes, upstream `ad5c5e91` post-2.14.1 disposition, and architecture decision rows. Update tracking/audit registers, link/path notes, workstream matrix arithmetic, parity/interoperability feature rows and documentation/skill pointers without changing runtime code or claiming dynamic validation. | Run documentation/navigation, `agent-maintenance.yml`, `validation.yml` source-docs/skills/static contracts, `check-doc-nav.pl`, link checks and the relevant static checkers on an authorized descendant; preserve manual approval guards. |
| REG-0507 | STATICALLY_CONFIRMED I2PTunnel Java config parity (PROTO-4513) | Java `TunnelController` fields and `option.*` spellings were ignored or conflicted with native flat keys; `useSSL`, `proxyAuth`/`outproxyType`, `persistentClientKey`/`sharedClient`, `signaturetype`, `targetForPort.*`, `spoofedHost.*`, `keepalive.i2p` and `i2ptunnel.ircclient.enableDCC` did not follow Java fail-closed behavior; `delayOpen` had no lifecycle, validation, rollback or persistent-identity reload support. Add `TunnelConfigParser.h` shared alias normalization with conflict rejection and no value echo (type remaps `httpclient`→`httpproxy`, `httpserver`→`http`, `ircserver`→`irc`; persistent/transient key gating; `useSSL` mapped to listener/backend TLS only for supported types and rejecting proxies/unknown values; proxy auth/outproxy/signature/address-helper/compression mappings with credential fail-closed and stale-credential removal; Java DCC opt-in consumed while native DCC/XDCC rejection remains; malformed/unsupported `delayOpen` rejected). Implement `I2PClientTunnel` exclusive-private destination suspension/resume on first local connection with rollback/stop, persistent-identity reload handoff in `ClientContext`, case-insensitive `targetForPort`/`spoofedHost` prefixes and slash-safe `keepalive.i2p` lookup; add `test-tunnel-config-input`, `test-i2ptunnel-targets`, `test-i2ptunnel-stop` and `test-i2ptunnel-http` coverage. | Run `test-tunnel-config-input`, `test-i2ptunnel-targets`, `test-i2ptunnel-stop`, `test-i2ptunnel-http` and the mixed tunnel/proxy harness on an authorized descendant; verify alias/conflict/type maps, useSSL/proxy/DCC/credential negatives, delayOpen lifecycle/reload/persistent-identity rollback and keepalive/target/spoofed parsing. |
| REG-0508 | STATICALLY_CONFIRMED Windows desktop orderly session shutdown (CONC-4510) | The Win32 desktop window procedure handled neither `WM_QUERYENDSESSION` nor `WM_ENDSESSION`, so session end could bypass the ordered daemon stop or close before the committed result. Add one-shot `DesktopSessionEnd` allowing the query and consuming only committed `wParam` TRUE, request immediate daemon shutdown and destroy the owner window on the GUI thread so `RunWin32App` returns and `i2pd.cpp` stops the daemon once; extend `test-win32-shutdown-deadline` with canceled/committed/idempotent cases. | Run `test-win32-shutdown-deadline` and Windows desktop/service manual lanes; verify canceled session keeps running, committed session closes once, and SCM/service controls remain unchanged. |
| REG-0509 | STATICALLY_CONFIRMED static packaging Recommends and checker pins (PKG-4501) | Static Debian control lacked package recommends for CA certificates and logrotate used by installed fragments; the static RPM required logrotate but did not recommend CA certificates. Add `Recommends: ca-certificates, logrotate` to `contrib/static/debian/control` and `Recommends: ca-certificates` to `contrib/static/i2pd.spec`, and pin both in `tests/check-packaging.cmake` without adding optional mail/IRC/OpenPGP provider dependencies. | Run `check-packaging.cmake` and static packaging checks on an authorized descendant; inspect Debian/RPM metadata and verify router-only packages remain provider-free and installable on manual hosts. |
| REG-0510 | STATICALLY_CONFIRMED Android inverse-audit port normalization, reseed comment and final lock/fd/tombstone/selection review fixes (AND-4505) | `SettingsFragment` could write symbolic or leading-zero listener ports to `i2pd.conf`; bundled `i2pd.conf` wrongly described `zipfile` as accepting an HTTPS URL; final review found cross-process lock, descriptor/temp cleanup, tombstone/subset snapshot recovery, stale-staging/selection validation and diagnostic publication edge cases in `DataDirPolicy`/`RouterConfigStore`. Normalize router `port` (`auto` case-insensitive and leading zeros) to native uint16 decimal (0 for auto), display stored 0 as auto and preserve the stored baseline; correct the reseed comment to a local ZIP path only; harden `FileChannel` cross-process locking, no-follow/owner/regular validation, config read-via-fd and atomic temp/fsync/cleanup, tombstone/snapshot retry/subset rules, stale staging and selection publication; add `RouterDataDirPolicyTest` and extend `RouterConfigStoreTest`. | Build Android with Java 25 and run `RouterDataDirPolicyTest`, `RouterConfigStoreTest`, `RouterControlCodecTest` and existing JVM/device suites; verify port auto/leading-zero/case round-trip, reseed comment, fd/temp cleanup, lock/tombstone/selection recovery, symlink/foreign/non-regular refusal and API 29/current About/status UI. |
| REG-0511 | STATICALLY_CONFIRMED RouterInfo diagnostic accessor and NetDb final review/test fixes (PROTO-4511) | Strict SSU2 Yggdrasil exclusion removed the legacy diagnostic view needed by `routerinfo` listings; NetDb final review needed locked test-access helpers, excluded-peer validation/log-capture coverage and diagnostics distinguishing truncated from unimplemented 0x12 keys. Add `GetDiagnosticSSU2V6Address` for diagnostic CLI only while `GetSSU2V6Address`/`SelectAddress` keep Yggdrasil excluded, update `tools/routerinfo.cpp` to use the diagnostic accessor, lock test throttle/exploratory accessors, add `TestLookupExcludedPeerValidation` and `CaptureLogs` cases, and distinguish truncated vs parsed-but-unimplemented 0x12 diagnostics without enabling encryption. | Run `test-routerinfo-java213-parsing`, `test-routerinfo-update-transaction`, `test-netdb-store-lookup-hardening`, `test-netdb-lookup-wire-bounds`, `test-ssu2-address-negotiation` and `tools-smoke`; verify Yggdrasil diagnostic-only listing, 0x12 truncated/parse-only behavior, 512 exclusion validation/no partial reset and locked test access. |
| REG-0512 | STATICALLY_CONFIRMED final review/fix sweep for mail, Streaming/Datagram, TUI, I2PControl, docs/skills and inverse-audit boundaries (MAIL-4504, PROTO-4512, FEAT-0448, IPC-4505, DOC-4505, AUD-4501) | Final static review confirmed and completed remaining edge fixes: move-only `HeaderBlock`/parameter/reply/attachment/parser-staging wiping and move-source cleansing in mail while preserving zero-byte/empty/display-safe behavior; atomic UTF-16 Mapping option parse/serialize and zero-length/SYN MTU test expansion for Streaming/Datagram; `CloseTransferDetails` availability, `Perform` refresh, projection clearing and history/ring wiping in TUI; literal-null vs string `"null"` password, Host/id/params/Token ordering and `API:1` envelopes in I2PControl; expanded public docs/skills for proxy/netdb/post-2.14.1/I2PTunnel/Android/TUI/upstream sync; recorded intentional Windows AppContainer/LPAC/optional-app, ReactOS experimental/fail-closed, FreeDOS blocked and router-only package boundaries without closing unresolved external validation. | Run focused mail/Streaming/TUI/I2PControl tests and documentation/navigation/skills/workstream/knowledge checks on an authorized descendant; preserve all runtime/platform/provider evidence as pending and keep explicit boundaries. |
| REG-0513 | STATICALLY_CONFIRMED final integration scan fixes for HTTP interop negatives, I2PTunnel authenticated proxy compression fixture and RouterInfo legacy NTCP2 IPv4 fallback (SEC-4507, PROTO-4513, PROTO-4511) | Final integration scan aligned `tests/interop/proxy-service-probe.pl`, `tests/interop/tunnel-proxy-exchange.sh` and `tests/interop/README.md` native clearnet `192.0.2.1` negative expectations to native 503 (not 502/403), matching the expected no-outproxy response; corrected `tests/test-i2ptunnel-targets.cpp` to assert the authenticated HTTP proxy exposes no compression counters and rejects compression, with a separate unauthenticated `java-proxy-open` compression-enabled fixture; treated a legacy NTCP2 address with no host, port or caps as the historical IPv4 default in `RouterInfo.cpp` `AddressMatchesTransport`/`ComputeAddressTransports` and added the `test-routerinfo-java213-parsing.cpp` regression asserting v4 selection, v6 absence and `HasValidAddresses()`. | Run `interop-static`/`snark-interop-static` and the mixed tunnel/proxy harness, `test-i2ptunnel-targets` and `test-routerinfo-java213-parsing` on an authorized descendant; verify native/Java HTTP negative 503, authenticated no-compression versus unauthenticated compression behavior and legacy host-less/no-caps NTCP2 v4 fallback with host-less `caps=6` remaining non-v4. |
| REG-0514 | STATICALLY_CONFIRMED late 4.3.0 runtime/test-harness and packaging normalization | Sanitizer, reduced-build, Android and packaging runs on `177521f7f` exposed test-fixture and harness defects: the address-book property check matched its own `#prop` row, NetDb capacity used a zero identity key, the SAM synthetic control socket omitted handshake-done state so the expired default HELLO deadline closed the master session, the DHT bound check re-added an evicted zero peer, the IMAP LIST fixture prepended a second flags/delimiter tuple, the IRC `userhost-in-names` fixture omitted the client itself, `PrivateFile::List`/stage scanning shared the directory offset via `fcntl` so repeated listing returned empty, Android `compact-vector-paths.pl` retained a command-boundary space before negative operands, the Java Snark harness left an over-limit bandwidth estimate choking the replacement receiver after repair, Debian container validation lacked `git` for `BUILD_TESTING=ON`, `debian/tests/smoke` needed shellcheck braces, and `check-control-security.cmake` pinned the current SSU2 `plaintextLen` variable. Additional sanitizer-only failures exposed the same sweep: `Session::Retrieve` accepted a tagged OK without any untagged FETCH as an empty message (now requires a received FETCH), the address-book property-retry test read its storage after `Stop()` destroyed it (moved assertions to an external shared probe), one IRC test still expected plaintext to fail after a self NICK reset (aligned with the earlier NickTransition behavior), and shellcheck flagged POSIX `ulimit -c` in two CI scripts (documented SC3045 directives). The `abba4c8c3` diagnostic runs then exposed more warning/compile breaks: GCC 16 reported a constant array-bounds false positive in `ValidDestinationKeyRecord` and `Commands.h::ValidArgument`, MSVC C4458 flagged loop `i` shadowing `RouterInfo::Address::i`, Android Java rejected non-final captured `appContext`, mixed resource/string `setText`, nonexistent `Os.unlink` and `ProviderInfo.permission`, and MinGW rejected a narrow `SE_CHANGE_NOTIFY_NAME` macro, a const `SID` pointer and an undeclared `ERROR_ENV_VAR_NOT_FOUND`. The Java Snark harness now resends outstanding requests and retries stalled pinned peer requests after a 10-second zero-progress window and allows 180 seconds for the final recheck. The included Android dialog-authority contract now runs under CMP0054 NEW so quoted literal comparisons do not dereference unrelated CMake variables. A second `0b9842a8d` diagnostic pass exposed remaining compile/test mismatches: GCC rejected unqualified `AddressBookStorage` in the new probe, MSVC C4244 required explicit enum-to-`uint8_t` casts in Garlic ECIES clove filtering and RouterInfo family masks, Android instrumentation tests still used removed Material attr/overloads and missed `assertFalse`/mode parsing, and an Android SMTP PLAIN fixture omitted the third recipient reply. The next `d00dd387c` diagnostic pass exposed four Android UI instrumentation defects (missing `androidx.graphics.shapes` runtime, TextInputLayout's internal input frame, detached IrcViews relayout and ActivityScenario intent matching after onNewIntent), a stale IRC NICK alias expectation and extended-prefix `/mode` parsing bug, MSVC C4244/C4267/C4100 warnings in TorrentsTunnel, and a late Snark NJ stall requiring outstanding request resend. The same `d00dd387c` Windows MSYS2 run exposed platform-specific defects addressed in the next candidate: Windows `make_address` accepted numeric/hex IPv4 shorthand (BOB now requires a canonical dotted quad), implicit narrow `std::filesystem::path` conversion corrupted UTF-8 torrent metainfo names and RPC generic file paths (explicit UTF-8-to-UTF-16 helpers now build and render components, with fail-closed invalid input and a `generic_u8string()` regression), the Sybil report removal fixture created an inherited-DACL file instead of using `AtomicWritePrivate`, the router-file IPC fixture left its inherited-DACL test directory behind, `CreateRestrictedToken` rejected nonzero `SidsToRestrict` attributes (now zero), and the ConPTY observer inherited redirected parent standard handles instead of letting ConPTY supply them (now `STARTF_USESTDHANDLES` with null handles). The TSan lane also timed out in `test-routercontext-update-race`; the concurrency fixture now uses a bounded condition-variable gate and section markers instead of `std::barrier` so a stalled peer fails quickly and the timeout point is diagnosable. The `e811744a8` diagnostic pass then exposed an additional MSVC C4459 parameter `context` shadow in `I2PControlCertificate.h`, Material 1.14 `MaterialButtonGroup`'s unconditional trailing `GONE` overflow child in `UiStyleTest`, and a Java receiver peer disconnect in NJ OpenSSL 3.x that cannot recover through the 15-minute tracker announce floor (the harness now throttles a ten-second coordinator re-add of the tracker-recorded destination hash and clears the Java estimator on reconnect). The same pass reported a Windows MSYS2 startup-probe child exit `0xC0000022` (STATUS_ACCESS_DENIED) before main in `TestMinimalWorkerEnvironment`; the instrumented probe plus the `\KnownDlls` loader rule identified restricting SIDs limited to the user and Builtin Users. `CreateRestrictedWorkerToken` now also whitelists Everyone and Restricted Code while private pipe/default DACLs still exclude both, and validation/test hardening require all four restricting SIDs. Its TSan lane also timed out after the `fixed key writes` marker while retrying a throwing `std::call_once` guard; the lazy NTCP2/SSU2 static-key getters now serialize on the existing `m_StaticKeysMutex` with `New*KeysLocked` helpers and retain throwing-retry semantics, with fixed-key phase markers. The Windows MSYS2 token rerun then reached a pre-main `0xC0000135` (DLL not found) child because the workflow's repeated MSYS2 DLL-staging helper used unavailable `cmp` and misordered `sed -e ... -n` options; both startup-diagnostic and test-binary staging copies now use `sha256sum` and valid `sed -n -e` syntax. The same OpenBSD 8.0 run reported a `test-bob-command` timeout and a `test-unix-peer` destructor cleanup abort that masked its originating check; the diagnostic rerun showed the BOB fixture raced a real `localhost` resolver completion into `CompleteStart` (segfault) and the peer fixture could not saturate OpenBSD's `sominconn`-floored accept queue with 16 clients. The BOB fixture now uses a private idle-resolver test seam without arming a system lookup, the peer fixture allocates 256 backlog clients and unlinks its scratch socket on failure, and the Windows shutdown-deadline fixture avoids MSVC C4702 from an always-throwing inline lambda. Fix all listed fixtures/harnesses and wire `--write`-equivalent compact path output to the existing Android drawables without altering protocol behavior or weakened checks. | Re-run the exact-SHA manual matrix: Linux reduced/full/OpenSSL 3/4 and Snark `JJ/JN/NJ/NN`, OpenBSD/Windows, Android geometry/JVM/UI/signing, Validation sanitizers/static contracts, Packaging service contracts, Debian derivatives, Arch/Artix, Fedora RPM, Homebrew, AppArmor/reproducibility, Security, Agent Knowledge and release preparation; verify no local build/test was used and inspect exact artifacts. |

## December 30, 2026 independent static audit and mail/IRC modernization follow-up

All corrections below are **STATICALLY_CORRECTED** or
**STATICALLY_CONFIRMED** source changes originally prepared on the then
dirty worktree over `9eea32d8d`; the work was subsequently committed
through `ccf8b97d2`, with current reconciliation edits on the dirty
descendant described above. No compiler, test, validator, script,
emulator or workflow ran locally for that pass. Prepared manual cases are in
[`PENDING-VALIDATIONS`](../ci/PENDING-VALIDATIONS.md) (`VALIDATION-4508` through
`VALIDATION-4512`). Findings from six read-only audits and independent
review rounds were integrated or explicitly rejected with documentation;
REG-0481 through REG-0484 additionally record the optional mail/IRC
modernization synchronization pass (including RFC 2231 continuations and
Android safe HTML/Reply All/Invite handling).

| ID | Evidence and scope | Cause and correction | Regression |
|---|---|---|---|
| REG-0465 | STATICALLY_CONFIRMED torrent RPC audit (SNARK-4503) | `torrent-get` file names called `std::filesystem::relative` and could probe or throw on missing/raced leaves; `trackerStats` fabricated scrape/start/timeout values and overdue announce time; tutorial fields were stale. File names are now derived lexically from validated metainfo layout with generic UTF-8 separators, fabricated tracker fields are omitted, `announceState` is 0/1 from observable state with expired deadlines treated as 0 and `nextAnnounceTime` 0 when overdue, and docs match. | Run `test-torrents-rpc` and RPC loopback checks on a published descendant; verify missing files, unsafe paths, UTF-8 and expired/unsuccessful/successful tracker states. |
| REG-0466 | STATICALLY_CONFIRMED torrent comments audit (SNARK-4503) | Optional `filter` >64 bytes or non-string rejected otherwise valid requests; future ages mapped to epoch 0; Java uses ignored filter and 2005 epoch floor. `filter` is now ignored within overall payload bounds, ages clamp to Java's 2005 floor with int32 saturation, and timestamp-independent content dedupe is documented. | Run `test-torrents-comments` and Java/native synthetic `ut_comment` exchanges; verify filter variants, future ages, dedupe and ordering. |
| REG-0467 | STATICALLY_CONFIRMED torrent DHT audit (SNARK-4503) | Flat `m_Peers` cap let a malicious announcer fill all 128 slots and deny new peers; local slot handling was implicit. Add a bounded remote cache with stale/oldest deterministic eviction, one protected local/rendezvous slot and identity replacement, with deterministic timestamp test seam. | Run `test-torrents-dht-protocol` and DHT interop fixtures; verify clear, expired, tied, local-protected and identity-change cases. |
| REG-0468 | STATICALLY_CONFIRMED torrent limits/verification audit (SNARK-4503) | Fixed 10000 file limit and 40 peer default diverged from Java; local verification could announce trackers/seed availability before hashing existing SAF/disk bytes. Add section key `maxfilespertorrent` default 2000 (hard 10000), default peer ceiling 24 (hard 40), early creator traversal rejection, verification-pending gate for tracker/announce/seed and discovery, completion resume, and DHT config/publication wiring; DHT lookup/announce now also requires an awake tunnel pool and the periodic DHT schedule does not advance while waking. | Run `test-torrents-{creator,admission,scheduler,verify-parity,dht-protocol}` and SAF device flows; check config limit inheritance, 2000/24 defaults, 10000/40 caps and no announce before verification. |
| REG-0469 | STATICALLY_CONFIRMED Android SAF audit (AND-4505) | `beginCreation` timeout could orphan an admitted Binder job; write-open `ftruncate` preceded final cancellation check; `authorized()` demanded exact provider size while writes could extend/round. Add bounded binding/token cancellation queued with generation fencing, cancellation before mutation with explicit non-rollback, and declared vs verified length handling with partial/rounded bounds. | Run `TorrentSafCreationTest`, `TorrentSafStorageTest`, existing SAF JVM/device suites with pause/cancel, Binder death, revoked provider, short/rounding and concurrent provider cases. |
| REG-0470 | STATICALLY_CONFIRMED interoperability harness/docs audit | Snark `TEST-4706` declared S/Base32 while driver ran M/hex; static check split semicolons and failed; Snark static checks were not run by validation/Linux interop; validation/parity docs cited only REG-0439..0452 and old proxy; parser corpus 2.13.0 was conflated with target 2.14.1; `0x12` wording contradicted known-gap. Fix rows/checker/workflow wiring, add open TEST-4724–4726, move SAM report to TEST-4801, update registers/evidence wording and network netDb note. | Run `snark-interop-static`, `interop-static`, `workflow-static`, `skills-static`, `interop-helpers.t`, `snark-interop` and docs checks; keep all manual/approval guards and unexecuted statuses. |
| REG-0471 | STATICALLY_CONFIRMED TUI/i18n audit (SEC-4504) | Network worker markers reported monolithic while delegation was configured but unbound; Status labels were untranslated; FreeDOS naming diverged; new IRC SMP prompt key missing in three catalogs. Network markers now reflect configured delegation (OperationalMetrics retains 0/1/2), labels/role names use catalogs with seven new keys, FreeDOS is recognized in TUI and `PlatformCapabilities`, and IRC prompt plus QR accessibility strings are translated. | Run `test-tui-console`, `control-security-static`, `test-application-platform`, i18n/android locale checkers and Status/CLI isolation projection; verify `security.*` parse and ReactOS/FreeDOS/worker semantics. |
| REG-0472 | STATICALLY_CONFIRMED proxy numeric-target audit (SEC-4507) | IPv6 literals with noncanonical IPv4-mapped/compatible/translated or 6to4 suffixes, zone IDs and bracketed DNS names could bypass clearnet/loopback classification. Add strict textual IPv6 parser, byte-based embedded IPv4 checks, fail-closed bracket/port validation and reuse in URL/authority/SOCKS classification. | Run `test-proxy-auth`, `test-http-url`, `test-http-proxy-limits` and SOCKS exit checks with IPv4/IPv6 mapped, shorthand, octal, hex, zone-ID, bracket, port and malformed cases. |
| REG-0473 | STATICALLY_CONFIRMED SAM pending-resolution audit (PROTO-4511) | Pending UDP/STREAM-FORWARD hostname resolution kept a control read into the input buffer, blocking already-buffered second commands and causing a wire deadlock. Distinguish teardown probe reads, parse buffered prefixes while the probe targets the tail, relocate completed reads with `AppendControlRead()`, preserve disconnect detection and ordered replies. | Run `test-sam-stream-lifecycle` with loopback pipelined CREATE/ADD/FORWARD plus PING, timeout, stale generation, client close and probe cases; repeat under ASan/TSan. |
| REG-0474 | STATICALLY_CONFIRMED SSU2 audit (PROTO-4511) | Uncompressed RouterInfo exactly fitting a block was compressed/failed; oversized RIs were flooded without the Java 3 KiB threshold; data packets lacked periodic DateTime/skew handling; termination omitted NewToken; PathChallenge/Response framing rejected non-8-byte challenges; data-phase RouterInfo updates did not refresh the NewToken policy. Add exact-fit/3072 threshold, periodic DateTime and established skew observation, termination NewToken for Java reasons, bounded challenge forwarding and data-phase `m_ShouldSendToken` refresh from the updated signed capabilities. | Run `test-ssu2-payload-blocks` and `test-ssu2-control-plane`; exercise exact MTU, 3071–3073 RI, 256-packet DateTime, clean close/reconnect and path challenge lengths. |
| REG-0475 | STATICALLY_CONFIRMED LeaseSet2 audit (PROTO-4511) | Local encrypted LS2 outer expiry was truncated at the next UTC midnight; LS2/MetaLeaseSet properties accepted non-ASCII keys or values that Java's `DataHelper.writeProperties(..., utf8=false)` re-reserializes through the low UTF-16 byte, so valid-looking native records fail Java signature verification. Preserve the signed inner lifetime relative to the published timestamp with a 16-bit wire clamp, and reject non-ASCII, unsorted or duplicate property keys/values fail-closed before insertion. | Run `test-leaseset2-java213-regression`, `test-leaseset-encrypted-freshness`, `test-leaseset2-enc-types` with crossing midnight, 0xFFFF clamp, non-ASCII/supplementary keys and values, duplicate and malformed properties. |
| REG-0476 | STATICALLY_CONFIRMED NTCP2/netDb/OTR audit (PROTO-4511) | NTCP2 rejected Termination blocks over 9 bytes; hidden non-floodfill dropped own-key lookups; OTR SMP pending frames were consumed before early-return operations and IRC could disconnect on non-sendable timeout frames. Accept trailing termination bytes, admit own-key hidden lookups without cache leakage, merge/validate OTR pending frames across timeout and conversation replacement correctly, and discard bounded non-sendable provider groups without killing the session. | Run `test-ntcp2-handshake-bounds`, `test-netdb-*`, `test-irc-otr`, `test-irc-session` under ASan/TSan; verify hidden own lookup, 9/10-byte termination, SMP timeout + Encrypt/Decrypt, invalid args and blocked/full queue. |
| REG-0477 | STATICALLY_CONFIRMED storage durability audit (SEC-4507) | Directory `fsync` failures on macOS/unsupported filesystems could report failure after unlink/rename already succeeded in sybil/mail/worker/torrent/FS publication paths. Add inline `SyncDirectory` policy tolerating only EINVAL/ENOTSUP/EROFS for directory descriptors while keeping file `fsync` and all other errors strict, and route all directory sync sites through it. | Run `test-artifact-storage`, `test-mail-workspace`, `test-datastorage-worker`, `test-router-storage`, `test-torrents-security`, `test-application-platform`; verify injected unsupported-success and real errors. |
| REG-0478 | STATICALLY_CONFIRMED Android UI/a11y audit (AND-4505) | Setup completion could stick after saved-state return; `getDelegate()` called before AppCompat attach; IRC STOP discarded close tasks; address-book refresh shared busy flag; delayed torrent callbacks survived view destruction; QR lacked description; settings filter kept guidance rows; privileged permission flag was treated as strong export protection. Use lifecycle-safe setup retry, `AppCompatDelegate.setDefaultNightMode` before attach, caller-runs close, dual in-flight refresh tracker, cancellable callbacks, localized QR description, filtered guidance rows and signature-only permission bases. | Run Android JVM/instrumented suites (`AddressBookRefreshTest`, `UiDialogLifecycleTest`, `SettingsAppearanceTest`, `IrcFragmentTest`, `TorrentDialogLifecycleTest`, `RuntimeAdminParityTest`, `LocaleResourceTest`, `SecurityStatusTest`, `RouterComponentAuthorityTest`) on API 29/current and verify themes/locales/TalkBack. |
| REG-0479 | STATICALLY_CONFIRMED OpenBSD policy audit (HARDEN-4502) | Audit assumed inherited channel sendmsg/recvmsg needed `unix`; official OpenBSD kernel/pledge mapping and existing `RunReseedVerifier` (`stdio` plus Channel) show `stdio` permits addressless sendmsg/recvmsg on an already-open connection, so adding `unix` would grant new AF_UNIX socket authority. Keep minimal promises (only Network has unix), retain O_PATH/FD_CLOEXEC checks and add role channel I/O + imsg fd-passing/deadline/envelope regressions; document separation. | Run `test-privsep-openbsd-policy` and `test-privsep-openbsd-imsg` on OpenBSD 7.7–8.0 hosts and verify role channel frames, network denial, O_PATH rejection, endpoint budget and descriptor cleanup. |
| REG-0480 | STATICALLY_CONFIRMED packaging/Windows/upstream audit | `check_irc_example` stripped all commented example lines and failed every bundled IRC config; MSYS2 DLL staging assumed `/clang64/bin` output without verification; Windows runtime contract did not pin `CREATE_UNICODE_ENVIRONMENT`; upstream ledger stopped at `27b219d`. Fix commented-example parser with fixtures, robust documented DLL closure/import verification (ignoring unresolved API-set entries consistently with PE import checks while rejecting other unresolved entries), static minimal-env flag pins and record `2b9d7aec` Streaming adaptation. | Run `check-packaging.cmake`, `check-ci-runtime-contracts.cmake`, `check-workflows.pl`, Windows MSYS2/MSVC jobs and `test-privsep-windows-supervisor`; verify DLL staging, low-integrity SACL/service account and restricted-token behavior manually. |
| REG-0481 | STATICALLY_CONFIRMED mail protocol/MIME/OpenPGP/security corrections | SMTP lacked AUTH PLAIN fallback and rejected RFC 5321 251/252 recipient replies; POP3 and MIME rejected valid zero-length/header-only messages; HTML dropped safe link targets and allowed a suppressed `</a>` to alter link state; PGP/MIME security leaves were exportable attachments; RFC 2231 continuations were rejected; OpenPGP Windows cancellation could leave decrypted `Opened` bytes uncleansed; `OpenPgpWorker.cpp` used `closefrom(3)` as an int on OpenBSD; `GpgmeProvider.cpp` missed `<fcntl.h>` and case variants could share a Windows keyring; workspace Sent eviction/contacts/account cleanup and `Submission` lacked complete wiping; `AppendContact` accepted malformed commas. Add PLAIN fallback and 251/252 acceptance, empty-message handling, safe link bracket projection, non-exportable PGP leaves, RFC 2231 continuations, RAII cleansing, Windows cancel cleanup, OpenBSD closefrom call, include fix, case-insensitive account uniqueness and strict contact validation. | Run `test-mail`, `test-mail-imap`, `test-mail-pgp-mime`, `test-mail-workspace`, Android `MailMessageTest`/`MailProtocolTest`, and OpenBSD/Windows provider checks; verify PLAIN/251/252, empty bodies, continuation labels, link safety, PGP leaf export refusal, cancellation cleansing and no duplicate case accounts. |
| REG-0482 | STATICALLY_CONFIRMED IRC protocol/IRCv3/OTR corrections | IRC registration ignored a configured alternate nickname error and held the stream on unknown `CASEMAPPING`; queued lines could kill sessions on peer nick/quit or self part/kick; `CHANTYPES`/`IsChannel` omitted `+`/`!`; OTR was disabled after a nickname change and libotr `Poll()` discarded emitted heartbeats/disconnects; direct OTR frames over 350 bytes were rejected despite the IRC line budget; profile paths could overlap; `USER` filter retained arbitrary servername/realname padding; IRCv3 lacked invite-notify/chghost/userhost-in-names/standard-replies. Add alt-nick fallback, nonfatal unknown case mapping, cancel unsent transition packets, expanded channel prefixes and IRCv3 capability handling, OTR poll capture/validation, line-bounded frame validation, profile overlap checks, Java-consistent `USER` rewriting, and OTR-after-nick/query admission. | Run `test-irc-protocol`, `test-irc-session`, `test-irc-workspace`, `test-irc-isolated`, `test-irc-tunnel`, `test-irc-otr` (with independent OTRv3 peer), `test-i2ptunnel-stop`, Android `IrcWireTest`/`IrcPresentationTest`/`IrcIsolatedServiceTest`; verify queued transitions, alt nick, new caps, poll frames, direct large frames and no plaintext fallback. |
| REG-0483 | STATICALLY_CONFIRMED TUI/Android/i18n/capability corrections | Mail confirmation prompts ignored the selected Vi/Emacs profile and disabled optional feature keys silently; a `p` branch made the OpenPGP key screen unreachable; IRC prompt selections were invisible and page profiles had no navigation; Android lacked safe HTML projection, Reply All, SMTP PLAIN fallback and invite event rendering/translations; `CredentialProtection` reported Partial on platforms with no wired native adapter. Apply profile-aware confirmations, explicit unavailable notices, reachable OpenPGP keys, visible IRC selection/page navigation, bounded safe HTML projection, Reply All validation, Android PLAIN/251/252 support and Invite rendering, four-language strings and honest `BLOCKED_BY_PLATFORM` capability reporting. | Run `test-mail-workspace`, `test-tui-workspace`, `test-application-platform`, `test-irc-workspace`, Android JVM/instrumented suites (`MailMessageTest`, `MailProtocolTest`, `LocaleResourceTest`, `IrcWireTest`, `IrcPresentationTest`, `IrcFragmentTest`, `MailLifecycleTest`, `MailDocumentTest`) on API 29/current; verify four-locale strings, no active HTML, visible links and no silent plaintext fallback. |
| REG-0484 | STATICALLY_CONFIRMED CMake/packaging/docs/interoperability synchronization | CMake accepted OpenPGP/OTR requests on experimental ReactOS, gave misleading Android optional-client warnings and omitted optional target status lines; docs claimed manuals depended on `I2PD_INSTALL_DOCS` and omitted optional client components/dependencies/OpenPGP packaging limits; mail/IRC/OTR/PGP interoperability matrices lacked SusiMail, filter, independent OTR and PGP/MIME rows. Add explicit ReactOS provider gating, Android warnings and configure status, document component/manual/dependency/packaging boundaries and add pending interoperability scenarios; update tracking and all four catalogs. | Run `check-build-system.cmake`, `check-packaging.cmake`, `check-workflows.pl`, i18n locale checkers and the documented manual CMake/package matrix on an exact published descendant; keep all mixed/live cases `NOT_EXECUTED`. |

| REG-0485 | STATICALLY_CONFIRMED netDb/LeaseSet/I2CP parity corrections (PROTO-4502) | Pending LeaseSet DatabaseStore replies were classified before validation and could consume the pending generation even when the store was rejected; zero identities could occupy the pending table; hidden own-hash LeaseSet lookups could still consult the cache or emit search replies; LS1 stores did not bind the parsed identity to the requested storage key; the I2CP client version comparator did not follow Java `VersionComparator` length/prefix ordering or fail-closed overflow direction; LS2 property parsing accepted non-ASCII bytes that Java cannot re-verify. Validate before claiming the pending entry, restore rejected claims, reject zero identities, drop all hidden non-self lookups before cache/search, bind LS1 stores to their identity key, implement Java length-first/overflow-negative comparison, and reject non-ASCII/unsorted/duplicate LS2 properties. | Run `test-netdb-store-lookup-hardening`, `test-i2cp-session-lifecycle`, `test-leaseset2-java213-regression` on a published descendant; verify expired/rejected restore, zero identity, hidden self lookup without cache leakage, LS1 key binding, comparator suffix/overflow cases and ASCII property rejection. |
| REG-0486 | STATICALLY_CONFIRMED TUI redesign/theme/terminal review fixes (FEAT-0444, FEAT-0445, FEAT-0446) | Independent review found `main.cpp` overview diagnostics called an undeclared `line` helper; `SupportsBracketedPaste` excluded `unknown` before checking program/environment hints; a test literal used an invalid `\x8DB` escape; first-run Welcome auto-saved preferences (persisting CLI overrides and overwriting malformed/commented files); new diagnostic labels lacked catalog entries; main grapheme helpers were still scalar; U+200D was treated as a joiner despite sanitization to `?`; privacy reset left stale `m_Error`/plan state; malformed rows falsely marked lists truncated and narrow tunnel titles hid truncation; empty-b32 destination rows had empty labels. Add the overview `line` lambda, remove `unknown` from excluded families, split the test literal, mark Welcome unsaved for explicit `:write`, translate/add catalog keys, use `NextGrapheme` in main helpers, treat U+200D as a sanitized separate replacement, clear error/plan/profile state on privacy/reset, trust server truncation flags and prefix indicators, and fall back to base64 for blank b32 labels. | Compile and run `test-tui-terminal`, `test-tui-workspace`, `test-tui-line-editor`, `test-tui-pty` and `test-control-security` on an authorized descendant; verify Welcome persistence policy, privacy reveal freshness, narrow-screen truncated titles, grapheme wrapping/truncation, Windows/Unix truecolor/paste hints and i18n catalog parity manually. |
| REG-0487 | STATICALLY_CONFIRMED Android Material redesign review fixes (AND-4502) | Independent review found Address Book custom positive listeners bypassed the review builder's `isShowing()` guard, allowing stale clicks to submit mutations; the new local-network settings dialog lacked `UiAppearance.protect`, used nested stacking and did not clean up on `show()` failure; `SettingsAppearanceTest` still inspected `EditText.getError()` although production now sets `TextInputLayout.setError`; the permission result callback lacked view/state checks; torrent search used `String.valueOf(null)` as `"null"`; unused duplicate danger styles existed. Add `dialog.isShowing()` to all seven listeners, protect and replace-register the local-network dialog with failure cleanup, guard the permission callback, update the instrumentation assertion to `TextInputLayout`, preserve null torrent text, remove unused styles, and add static/JUnit-report guards. | Build and run Android JVM tests (`SettingsRestartTest`, `HostsExportFilterTest`, `TorrentInputPolicyTest`, existing suites), instrumented `SettingsAppearanceTest.logsClaimCaptureProtectionWhileVisible` and UI/accessibility lane on API 29/current; verify four-locale resources, stale click refusal, protected dialog windows, local-network API 29/37 paths and danger role styles. |
| REG-0488 | STATICALLY_CONFIRMED branding/design-system/packaging review corrections (BRAND-4501) | Independent reviews found low-contrast docs CSS sidebar placeholder/focus, false transparent-knockout/icon/high-contrast claims and stale logo/platform mappings, inconsistent icon sizes and `currentColor` guidance, GitHub safe-area violations, teal scalable icons below 3:1, redrawn compact icons, validator SVG `#RRGGBBAA`/security/role gaps, Perl portability misclassifying the new shell mirror script, sync find failure masking, AppStream source checks breaking pinned 4.2.0 PKGBUILDs, missing packaging/workflow AppStream assertions, TUI security checker expecting `DisplayUnit` in main, `openi2pd Mail` casing drift, missing `:about` docs, Android reduced-motion button-group animation, weak checked-choice cue and danger-outline focus token. Fix CSS/nav/token mirrors, GitHub transforms, scalable icon palette and canonical compact exports, full validator roles/SVG checks/tests/mirror guideline check, Perl inventory and fail-closed sync script, PKGBUILD/checks/CI assertions/docs, TUI checker/casing/commands docs, Android button-group/motion/check-state/danger-focus and tests; remove obsolete `Openi2pd` token wording and sync all mirrors. | Run authorized `validate-branding.pl`, `validate-branding.t`, `perl-portability.t`, `maintenance-checkers.t`, `check-doc-nav.pl`/links, `check-packaging.cmake`, `check-build-system.cmake`, packaging-inventory fixtures, TUI native/PTY tests, Android JVM/instrumented/Lint/build, AppStream validation and manual visual checks; no dynamic evidence exists for this worktree. |
## December 30, 2026 security, isolation and packaging review

All corrections below are **STATICALLY_CORRECTED** source changes
originally prepared on the then-uncommitted worktree over `9eea32d8d`;
that work is now committed through `ccf8b97d2` (current dirty snapshot
disclaimed at the top of this file). No compiler, test, validator, script,
emulator or workflow ran locally. Prepared manual cases are in
[`PENDING-VALIDATIONS`](../ci/PENDING-VALIDATIONS.md) (`VALIDATION-4507`).

| ID | Evidence and scope | Cause and correction | Regression |
|---|---|---|---|
| REG-0462 | STATICALLY_CONFIRMED platform isolation review (HARDEN-4502, PORT-4505, AND-4504) | Linux seccomp used an enum order that could skip a stricter later filter and split partial cgroup writes (`//` root bypass, short-write continuation, capability EPERM case, exec-denial fixture `/bin/true`); OpenBSD imsg tests expected `Malformed` for an oversized Ping, did not propagate the CMake `I2PD_HAVE_IMSGBUF_GET` branch, `AdoptValidated` left `Transport` policy, malformed payloads bypassed envelope checks, and `AdoptValidated`/accept hardening regressed on hosts where `SO_ACCEPTCONN` is unsupported; Windows rejected elevated-parent `LUA_TOKEN` via `TokenElevation`, accepted extra/disabled capabilities, compared pipe SIDs textually, allowed an AppContainer role to skip container/low-integrity checks, lacked MSYS2 DLL staging and minimal-environment test edge handling; Android status did not validate XML sections/cleartext exceptions or strong permission levels and JUnit fixtures omitted the new device case. Fixed with restriction-bit socket filters, cgroup validation/single-write, OpenBSD cmake/tests/envelope/endpoint and Darwin/NetBSD fallback, Windows token/capability/canonical-SID/strict-accept + explicit test seam/protected-DACL fixture/workflow staging, and Android XML/permission/static checks. | Run `test-privsep-linux-sandbox`, `test-privsep-protocol`, `test-privsep-openbsd-{imsg,policy}`, `test-freebsd-capsicum`, `test-privsep-windows-{ipc,isolation,supervisor}`, `test-application-platform`, Android JVM/device suites, and control-security static checks on Linux/OpenBSD/FreeBSD/Windows/Android; validate MSVC and MSYS2 elevated/non-elevated lanes. |
| REG-0463 | STATICALLY_CONFIRMED core security/privacy review (SEC-4505, SEC-4504) | SAM could consume a pipelined command while a control read was pending; BOB asynchronous replies could overlap the shared send buffer; HTTP/SOCKS accepted IPv4 octal/hex/shorthand/port spellings; Sybil direct removal omitted private directory/leaf checks and fsync; mail linked-stage recovery rejected the valid two-link crash state; several logs emitted full local paths; TUI reported reseed from configuration and lacked ReactOS/confirmed-log semantics. Fixed with SAM read guard, bounded BOB reply queue, canonical numeric/port classification, Sybil private directory helper/removal checks, mail two-link stage rule, `LogPathLabel` redaction and TUI status/doc corrections; libotr SMP audit finding was verified as a false positive (`otrl_sm_state_free` resets and retains the state struct). | Run `test-sam-stream-lifecycle`, `test-bob-command`, `test-irc-otr` under ASan/TSan, `test-proxy-auth`/`test-socks-resolve`, `test-artifact-storage`, `test-mail-workspace`, `test-tui-console` and log-redaction capture; inspect ordinary worker/daemon logs for full local paths. |
| REG-0464 | STATICALLY_CONFIRMED supply-chain, examples and service audit (SEC-4506) | Static musl, Docker, Homebrew and Guix builds did not enable `WITH_HARDENING`; IRC ILITA/Irc2P examples shared `irc-keys.dat` and collided/inverted ports `6668`/`6669`; SysVinit trusted an existing directory without owner/group/mode checks; SELinux documentation pinned the obsolete 4.1.0 RPM example. Fixed recipes/assets/init script/doc and extended `check-packaging.cmake`, `check-services.cmake` and Android tunnel guards. | Run packaging/workflow/service/security static checks; authorized static musl/Docker/Homebrew/Guix hardened builds; Devuan SysV failure/success paths; enforcing SELinux/AppArmor checks on a real host. |

## December 30, 2026 cumulative feature review follow-up

All corrections below were integrated statically after independent read-only
reviews over the then-uncommitted worktree on `9eea32d8d` (now committed
through `ccf8b97d2`); no local build, test, validator, script or workflow ran.
They are **STATICALLY_CORRECTED** and await the
[pending validation](../ci/PENDING-VALIDATIONS.md) campaign.

| ID | Evidence and scope | Cause and correction | Regression |
|---|---|---|---|
| REG-0456 | STATICALLY_CONFIRMED Snark interop harness | `replaceReceiver`/`repair` declared `throws Exception` although `MetaInfo(InputStream)` declares `Throwable`; timeout diagnostics were dropped because `recordFailure` rejected `-` and messages exceeded 400 chars. Both methods now declare `Throwable`, failure detail allows `-` up to 512 chars, the metainfo handoff comment is accurate and `check-snark-interop.cmake` pins the fresh receiver, `stopTorrent`, new peer ID, repair measure and native peer-drain barrier. | Manual `snark-interop` Linux matrix `JJ/JN/NJ/NN` on a published descendant; Java compile and diagnostic capture. |
| REG-0457 | STATICALLY_CONFIRMED mail contacts and stage cleanup | `AppendContact` rejected `user@mail.i2p` before duplicate comparison, contradicting `test-mail-workspace`; the Unix stage removal rechecked only device/inode before unlink; help text claimed removal on Windows. `AppendContact` now validates the local part, preserves original spelling/suffix and matches case-insensitively; `RemoveStage` rechecks private mode/owner/links and `Unchanged` before unlink; help text describes Unix removal and Windows manual guidance. | `test-mail-workspace` contacts/stage cases plus manual Windows UI check. |
| REG-0458 | STATICALLY_CONFIRMED torrents RPC precedence and empty tracker list | `torrent-set` rejected unsupported keys before the documented `ids` scope check, and accepted empty `trackerAdd` was not treated as a no-op. Selection scope is now checked after `trackerAdd` syntax and `ids` parsing and before unsupported-key rejection; empty tracker arrays are no-ops; `test-torrents-rpc` pins partial+unsupported precedence and empty-tracker partial IDs; tutorial fields (`sizeWhenDone`, `haveValid`, `fileStats`, priority) match the implementation. | `test-torrents-rpc` on a published descendant; live RPC checks remain pending. |
| REG-0459 | STATICALLY_CONFIRMED BOB/SAM resolution lifecycle | Pending host resolution left no read armed (client close not observed), BOB could create/register a destination or proxy after a nickname collision, and `BOBCommandChannel::Stop` iterated destinations before joining the service thread; SAM numeric shorthand/hex forms reached DNS and resolver allocation sat outside `try`. BOB now keeps one bounded read outstanding while resolving, revalidates nickname/proxy ownership and open state in `CompleteStart`, and joins before stopping destinations; SAM arms a bounded control read probe while UDP forward or STREAM FORWARD resolution is pending, centralizes numeric-like host rejection and moves resolver allocation inside `try`. | `test-bob-command` client-close/timeout/stop and `test-sam-stream-lifecycle` UDP host resolution plus manual disconnect/restart checks. |
| REG-0460 | STATICALLY_CONFIRMED IRC/OTR SMP safety | Workspace review trimmed leading spaces so whitespace-only/oversized secrets disagreed with Session; timeout/protocol-error/quiet-abort discarded the `SMP_ABORT` TLV; `otrl_sm_state_free` was never called; oversized prompt text used the empty-secret message; `DrawReview` had an unmasked `Review::Smp` fallback. Session now shares one exact secret parser/validator; timeout and `SMP_ABORT` errors build real abort frames drained through `Session::Tick`/`PrivateProvider::TakePendingFrames`; terminal events/abort/timeout free SMP MPIs; the prompt reports an oversized secret; `Review::Smp` renders masks only; tests cover whitespace/leading boundaries. | `test-irc-otr`, `test-irc-session`, `test-irc-workspace` and live independent OTRv3 SMP question/shared-secret checks. |
| REG-0461 | STATICALLY_CONFIRMED Android, Nix and documentation review | The blinded-address base block left an active invalid `i2cp.leaseSetPrivKey = ...`; Nix hardening status/checkers did not pin the new directives; tunnel-proxy port 4444 conflicted with the built-in default without a note; static guards checked attach ordering globally and Fastlane only non-empty; upstream sync comment was ambiguous and internal DOC pins stale. The placeholder is commented, compatibility/README/INIT-SYSTEMS rows updated, `check-services.cmake` and `check-packaging-inventory.pl` pin restart/hardening directives, the proxy note and sync comment are corrected, attach ordering is scoped to `attachBaseContext`, Fastlane text must retain `I2P`, and stale internal pins marked historical. | Run `services-static`, `packaging-static`, `check-android-dialog-authority.cmake`, docs/link checks and NixOS host evaluation. |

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
corresponding [pending validation](../ci/PENDING-VALIDATIONS.md).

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

## December 30, 2026 second static pass (historical baseline `13b3a4b64`)

These corrections were originally prepared after the `13b3a4b64` baseline
without a commit, build, test, workflow or project-script run; they are now
included in the committed series through `ccf8b97d2`, with the current
dirty snapshot disclaimed at the top of this file. All are
**STATICALLY_CORRECTED**.

| ID | Evidence and scope | Cause and correction | Regression |
|---|---|---|---|
| REG-0449 | STATICALLY_CONFIRMED core lifecycle, netDb and garlic hardening | `TunnelPool::TestTunnels` covered only randomness generation while test-message/ECIES/header helpers could also draw hidden random IDs; the whole test construction now shares the fail-closed boundary. The final SSU2 `FlushData()` is isolated like per-packet handling. `ClientDestination::Start()` now rolls back started listeners and LeaseSet state on partial failure. Non-floodfill DatabaseStore go-away is sent only after structural entry parsing, never from a hidden router or our own key. Nested garlic cloves (type 11) are rejected before allocation as documented upstream hardening diverging from Java and recorded in `known-differences.md`. `O_NOCTTY` guards cover the changed open sites. SAM logs its actual bound TCP endpoint after port-0 resolution. | TEST_PREPARED: nested-garlic guard and SAM bound-endpoint log pinned in `check-control-security.cmake`; existing SSU2, tunnel-pool, destination and netDb fixtures need extension for the new boundaries and provider failure cases. No dynamic run yet. |
| REG-0450 | STATICALLY_CONFIRMED privilege separation and platform confinement | Windows private reads now retain every ancestor directory handle, not only the final one. Worker spawn and supervisor require an absolute executable path without NUL/device ambiguity; policy-only Network/Crypto/Admin roles refuse before AppContainer, pipe or process creation; accepted pipes must match AppContainer LPAC status and reject SID-lookup failures; AppContainer grants refuse reparse points. Linux `Admin` restricts filesystem reads; OpenBSD imsg payload is cleansed on every exit; `arc4random_buf` covers Apple and NetBSD. LogWorker `..` traversal regression added. | TEST_PREPARED in `test-privsep-windows-supervisor` (unsupported role refusal), `test-privsep-linux-sandbox` (Admin profile) and `test-privsep-log` (traversal); behavioral cases for reparse/absolute/LPAC/SID remain to be added. Native platform runs remain pending. |
| REG-0451 | STATICALLY_CONFIRMED TUI receipts and Android autostart | `ClientDisposition` now validates accepted and error receipts, rejects unknown keys and foreign fields per verb, checks accepted service/running tokens, and covers all terminal outcome actions (`sybil-run`, `tunnel-set`, etc.). Android autostart reads its marker on `CONFIG_IO` with a separate read generation instead of blocking the UI thread; the server omits synthetic applied-state fields from timeout-accepted receipts. Compile-free Android source contract pins the off-thread read and fencing. | TEST_PREPARED in `test-tui-console` and `check-android-dialog-authority.cmake`; device cases remain pending. |
| REG-0452 | STATICALLY_CONFIRMED torrents, tracker and RPC behavior | Tracker `lastUpdateTime` starts at 0 so never-announced trackers are not reported as successful; RPC `lastAnnounceResult` stays empty with `lastAnnounceSucceeded=false` until a real response. Initial announce jitter scales in 50-torrent batches, and a full upload queue sends Fast reject then revokes the slot with `SetUploadAllowed(false)`/CHOKE. `torrent-get` table format emits one stable header column per requested field and rows keep column alignment. JSON paths use UTF-8 conversion and `downloadDir` reports the torrents directory; RPC docs match the bounded ID parser and error ordering. RPC/facade start, stop and reannounce now gate valid torrents on the admin settings load finishing, preventing a pending disk load from being overwritten by defaults or announcing before pause policy loads. | TEST_PREPARED in `test-torrents-tracker-dispatch` (initial variance), `test-torrents-admission` (`LoadingSettingsTransferGate`); RPC table/UTF-8/tracker-stats/queue-full CHOKE fixtures remain to be added. Live tracker/peer checks remain pending. |

## December 30, 2026 follow-up

The local review began at `f22e36ff6`. Historical Linux logs below come
from `6a67a2fbd`. Each correction is STATICALLY_CORRECTED and needs the
corresponding [pending validation](../ci/PENDING-VALIDATIONS.md).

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
Consult the [test guide](../../../docs/testing.md) and [CI matrix](../ci/VALIDATION-MATRIX.md).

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

The [release matrix](../../../docs/releases/4.2.0.md#release-evidence) records the last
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
path below requires new evidence. See [pending cases](../ci/PENDING-VALIDATIONS.md).

| ID | Evidence and scope | Cause and correction | Regression evidence required |
|---|---|---|---|
| REG-0424 | HISTORICALLY_CONFIRMED [Perl quality](https://github.com/daviduhden/openi2pd/actions/runs/52628975072/job/162862201807) | Test::More completed but Perl::Critic rejected the long source SHA expression in tools/scripts/check-workflows.pl. Split it into literal parts in bbd3956c4. | TEST_PREPARED. Preserve provenance and guard mutations in maintenance-checkers.t and run the complete profile. |
| REG-0425 | HISTORICALLY_CONFIRMED external dependency failure on [Debian](https://github.com/daviduhden/openi2pd/actions/runs/52629030827/job/162862394130) and [Devuan](https://github.com/daviduhden/openi2pd/actions/runs/52629030827/job/162862394040) unstable | APT exited 100 before build. The devscripts chain required unavailable perl-openssl-abi-3. In contrib/ci/debian-derivative-test.sh bbd3956c4 resolves local build dependencies directly and checks them with dpkg. | REVALIDATION_REQUIRED. Other tools may still depend on the missing ABI. Retain Lintian and packaging checks. |
| REG-0426 | STATICALLY_CONFIRMED SAM numeric ordering | SAM.h padded shorter bounds. 29698eec preserves length and handles bare MAX=3. | TEST_PREPARED. Framing cases and eight real bridge comparisons in VALIDATION-0424. |
| REG-0427 | STATICALLY_CONFIRMED exploratory referrals | NetDbRequests.cpp queued only hashes and later forced direct requests. 25e8c451 keeps the original permission through both drains. | TEST_PREPARED. DSRM bounds, duplicate policy and isolated path observation. |
| REG-0428 | STATICALLY_CORRECTED CFG-TRUST | Daemon resolved names before certificate loading. The API omitted restrictions. Identity.cpp accepted short decodes. 27fece02e requires current anchors, canonical hashes and successful startup policy installation. It also serializes shared transport RNG access. | TEST_PREPARED. VALIDATION-0428 and TSan. Exercise failed startup and retry with worker logging. |
| REG-0429 | STATICALLY_CORRECTED destination admission | Destination.cpp published pools before setting restrictions. TunnelPool, SAM and I2CP could ignore incompatible neighbors or changed settings. 1966b65c, c5bea750 and e3432d75 validate construction, inheritance, sharing and renewal. | TEST_PREPARED. VALIDATION-0429 includes the eb09d762 loopback SESSION ADD rejection and retry. |

---

# Historical build and packaging regression register

The sections below preserve earlier build, packaging, Homebrew, Fedora,
Arch/Artix and 4.2.0 gate evidence from the prior internal register. They
predate the December 29–30 entries above and remain historical evidence for
the named revisions only; current-source validation remains pending.

## 4.2.0 release gates

Track [TF-1010](../ci/TEST-FAILURES.md) through the repeated sanitizer
failure and the subsequent lifetime correction. The Android service
fixture and Homebrew Linux ARM64 exit 132 also require fresh evidence.
A successful install does not establish that the installed command ran.

## December 26 static follow-up

- AND-DEC26 corrects the [Android service fixture](../ci/TEST-FAILURES.md).
- BREW-DEC26 adds [ARM64 process evidence](../ci/RUNTIME-ERRORS.md).
  The cause remains open.
- LS-DEC26 found two compile risks by inspection on fd7241f7f.
  The vector assignment in Destination passed a pointer and a length
  to an iterator-pair overload. The blind-cache and encrypted freshness
  fixtures used SecureBytes outside its namespace. Use the owning type
  throughout lookup and qualify the test references. Rebuild all native
  lanes before claiming a compiler result.

Use this index with the cumulative [compiler errors](../ci/COMPILATION-ERRORS.md),
[compiler warnings](../ci/COMPILATION-WARNINGS.md), [build patterns](../ci/COMPILATION-PATTERNS.md),
[runtime errors](../ci/RUNTIME-ERRORS.md), [test failures](../ci/TEST-FAILURES.md)
and [regression patterns](../ci/REGRESSION-PATTERNS.md). Preserve original paths
and revisions in historical observations. Append a result only for the
configuration that exercised the change.

## December 22, 2026

The observed revision is [138364f51e7ac1a7e8af34e6996d98e655c215c1](https://github.com/daviduhden/openi2pd/commit/138364f51e7ac1a7e8af34e6996d98e655c215c1).
All corrections below await manual CI on the successor revision.

| ID and evidence | Cause and affected files | Correction and required regression |
|---|---|---|
| BUILD-041, confirmed by CI | In tests/test-ntcp2-session-confirmed-payload.cpp lines 208 and 336, a helper's local using directive did not reach main. Byte spans and pointers cannot resolve the transport namespace. | Qualify both overloads. Check that truncated frames clear a prior RouterInfo length. Rebuild and run the test on each platform. |
| CI-1383, confirmed by CI | [Perl quality](https://github.com/daviduhden/openi2pd/actions/runs/51168914047/job/158033365910) passed Test::More. Artifact 17593483241 reports a negated match inside unless at tools/scripts/check-workflows.pl line 601. | Extract a positive JUnit operand check. Exercise ctest.exe, missing paths, empty quotes, redirects and command separators in tools/tests/maintenance-checkers.t. |
| ANDROID-1383, confirmed by CI | [Android Lint](https://github.com/daviduhden/openi2pd/actions/runs/51168935674/job/158033442276) reported MissingQuantity at values-es/strings.xml lines 264, 478, 504 and 791. The locale checker prohibited the required many category. | Supply many in all four plurals. Check both synthetic producers, missing many, unsupported few and the million-count display on device. Native Spanish retains two forms. |
| NET-1383, confirmed by static review | libi2pd/NTCP2.cpp merged short Options into fresh defaults. A default fixture could not detect the lost input snapshot. | Preserve the supplied policy for short Options. Check nondefault input, absent Options and malformed suffix separately. |
| IPC-1383, confirmed by static review | TorrentStorageWorker and Supervisor accepted mismatched operations on same-ID errors. Diagnostic detail came from the worker. | Match operation, ID and nonzero error code in Protocol.h and all storage consumers. Check configuration body, wrong type, stale ID and trailing data in the protocol and source contracts. |
| TUI-1383, confirmed by static review | TuiServerCommon reset submission IDs on restart. A delayed waiter could retire another command. TerminalUnix forwarded raw malformed and control bytes. | Publish only after thread creation, keep sequence identity across restarts and check before consuming results. Witness queue occupancy, restart and verify fresh results. Apply the same control mapping to layout and output. |
| CI-1383, confirmed by static review | A sanitizer upload path alone satisfied the checker even when the image was absent from the hash loop. A failed early object also blocked independent compilation. | Check both inventories independently. Retain the five additional regression images and use Ninja keep-going only on explicit Ninja builds. Preserve failing status, original timeouts and CTest gates. |
| ANDROID-1383, preventive migration | Java, AIDL and JNI names are embedded in build inputs, generated headers, tests, XML, reports and shrinker rules. Su3Bridge uses literal native lookup. | Move six source roots under dev/uhden/i2pd, preserve the router suffix and installation ID, check package paths and retain the bridge. Revalidate both ABIs, Javadoc, Lint, device and JVM results. Shrinking remains unvalidated. |

## Configuration evidence

BUILD-041 stopped twelve jobs before their full suites. The numbers below
are job IDs within each linked run. Earlier green comparisons apply only
to matching inputs.

| Run | Evidence on 138364f51 | Earlier comparison |
|---|---|---|
| [Linux](https://github.com/daviduhden/openi2pd/actions/runs/51168919627) | GCC 13 158033382266, Clang 17 158033382433 and reduced 158033382504 failed. Installation and both Java jobs passed. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860472205) for full floors. [9884a3053](https://github.com/daviduhden/openi2pd/actions/runs/51149439113) predates the reduced job, which has no green baseline in the sample. |
| [OpenSSL 3](https://github.com/daviduhden/openi2pd/actions/runs/51168925664) | Clang 158033405470, GCC 158033406202 | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860477886) |
| [OpenSSL 4](https://github.com/daviduhden/openi2pd/actions/runs/51168931012) | GCC 158033421372, Clang 158033421876 | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860483251) |
| [OpenBSD 8.0](https://github.com/daviduhden/openi2pd/actions/runs/51168939372) | LibreSSL 158033457468 | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860488255) |
| [Windows](https://github.com/daviduhden/openi2pd/actions/runs/51168944028) | MSYS2 158034382896 failed. MSVC 158033478178 canceled. Manual 158033477627 passed. | [92cd75e73](https://github.com/daviduhden/openi2pd/actions/runs/50918152805) |
| [Validation](https://github.com/daviduhden/openi2pd/actions/runs/51168914047) | TSan 158033366003, ASan+UBSan 158033366231, UBSan 158033366394 failed at compilation. Fuzz, source docs and static job passed. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860503916) |

Validated by CI on the observed revision only were [Android](https://github.com/daviduhden/openi2pd/actions/runs/51168935674)
including 75 API 29 tests without skips, [packaging](https://github.com/daviduhden/openi2pd/actions/runs/51168949508),
[agent maintenance](https://github.com/daviduhden/openi2pd/actions/runs/51168908917)
and the [focused instrumented OpenSSL test](https://github.com/daviduhden/openi2pd/actions/runs/51168955874).
The earlier [terminal type error](https://github.com/daviduhden/openi2pd/actions/runs/51162563279)
was cleared at compilation. The previous [Android overload failure](https://github.com/daviduhden/openi2pd/actions/runs/51162574397)
was cleared before the namespace migration.

External or infrastructure findings include runner Landlock ABI 8,
MSYS2 package notices, DEP-8 force-yes, AGP setVisible, protobuf Unsafe
and upstream Java deprecation and native access warnings. No suppression
was added. MSVC completion, macOS and 32-bit coverage, the new Binder
descriptors and long-running queue behavior remain open. No sanitizer
stack or runtime crash was established by the compile failures.

## December 22, 2026 follow-up on 4984bc2bf

The observed revision is [4984bc2bfc43376b9e6171512c881e6cfc9a3439](https://github.com/daviduhden/openi2pd/commit/4984bc2bfc43376b9e6171512c881e6cfc9a3439).
All corrections below await manual CI on the successor revision; no
local compilation, test execution, sanitizer run or package run was
performed.

| ID and evidence | Cause and affected files | Correction and required regression |
|---|---|---|
| BUILD-042, confirmed by CI | Newly reached test translation units had unqualified `RouterPublicationTestAccess`/`DATABASE_STORE_*`; a void `SetEnabled()` assertion; `original` used before declaration and ambiguous `\x..A` hex escapes; MinGW `near` macro collision and missing `NLM_CONNECTIVITY_*_LOCAL`; MSVC C4456 in `TuiProtocol.h`; GCC array-bounds on `tampered.back()`; GCC array-bounds warning in `NTCP2BlockReader::Next()`. | Qualify test symbols, assert the observable private-comment state, move the fixture declaration and split hex literals, rename `nearLimit` and use universally declared subnet bits, rename inner TUI locals, guard nonempty vectors before `back()`, and make the block reader check bounds before forming a header view. Add the NTCP2 nonzero-cursor regression. Rebuild and run all native lanes. |
| CI-4984, confirmed by CI and static review | Perl::Critic reported `record` as ambiguous in `check-workflows.pl`; the workflow checker consumed only the first line of a continued sanitizer image loop, accepted redirection tokens as JUnit paths, and did not require `set -euo pipefail` on the identity step; the symbolizer test was always true and `LD_LIBRARY_PATH` gained a trailing empty component. | Rename the checker variable, join shell continuations for the loop parser, reject FD/embedded redirections in JUnit operands, require the identity-step shell guard and upload directory, check the resolved clang path, and use conditional `:+` path joins. Extend the negative fixtures and re-run Perl quality/static checks. |
| IPC-4984, confirmed by static review | `StorageRequestSequence::Cancel` let a lower future ID overwrite a pending higher cancellation; stale IDs in TorrentStorage/RouterStorage did not charge the violation budget; authorized flat DHT metadata could be written/read but not removed; reply handlers classified descriptor presence from stale `fd` values after closing. | Retain the first live cancellation, charge stale replies consistently, pass the authorized-DHT predicate to metadata removal, and capture descriptor presence before closing/resetting. Add sequence and delegated DHT removal regressions. |
| BUILD-4984, confirmed by static review | The linked OpenSSL probe omitted `EVP_EC_gen`, hostname setters and SipHash; the exported package config treated a linked `Boost::Container` as optional; fixture/interop helper executables lacked assertion preservation; the static RPM omitted bundled third-party notices. | Reference every selected linked OpenSSL capability, export `Boost::Container` as a required component when the producer links it, enable test assertions for helper executables, and install `BUNDLED-NOTICES` in the static RPM with packaging checks. |
| ANDROID-4984, preventive documentation | Historical rebranding rows still named `org.openi2pd.router` after the package move to `dev.uhden.i2pd.router`. | Mark historical rows and update the current namespace while preserving the stable installation ID and action strings. |

## Configuration evidence

| Run | Evidence on 4984bc2bf | Earlier comparison |
|---|---|---|
| [Linux](https://github.com/daviduhden/openi2pd/actions/runs/51176321475) | GCC 13, Clang 17 and reduced builds failed on test qualification/comment fixtures; install and both Java interoperability jobs passed. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860472205) |
| [Linux OpenSSL 4](https://github.com/daviduhden/openi2pd/actions/runs/51176332490) | GCC similarly reached the tests and also reported the `test-leaseset2-java213-regression` array-bounds error under `-Werror`; Clang failed the same fixtures. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860483251) |
| [Linux OpenSSL 3](https://github.com/daviduhden/openi2pd/actions/runs/51176326910) | Both Clang and GCC failed at the same test fixtures; GCC also reported the LeaseSet array-bounds error. No additional diagnostic appeared. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860477886) |
| [Validation](https://github.com/daviduhden/openi2pd/actions/runs/51176315220) | All three sanitizer jobs failed at the same test compilation fixtures; Perl quality passed Test::More and failed Critic on the ambiguous `record` name; source docs, fuzz smoke and agent-skills static passed. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860503916) |
| [Windows](https://github.com/daviduhden/openi2pd/actions/runs/51176348325) | MSYS2 failed on the new fixture qualification, `near`, and missing MinGW connectivity enum names; MSVC failed compiling `i2pd` on C4456; the compiled manual succeeded. | [92cd75e73](https://github.com/daviduhden/openi2pd/actions/runs/50918152805) |
| [OpenBSD](https://github.com/daviduhden/openi2pd/actions/runs/51176343491) | LibreSSL job completed with the same test fixture compile errors and no additional diagnostic. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860488255) |
| [Android](https://github.com/daviduhden/openi2pd/actions/runs/51176338356) | Validated by CI on 4984bc2bf: arm64/x86_64 build, JVM unit tests, Lint and API 29 UI/instrumentation passed; signing was skipped. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860498805) |
| Packaging, instrumented TSan, agent knowledge | [Packaging 51176353086](https://github.com/daviduhden/openi2pd/actions/runs/51176353086), [TSan 51176357518](https://github.com/daviduhden/openi2pd/actions/runs/51176357518) and Agent Knowledge Validation 51176310055 succeeded on 4984bc2bf. | [993377e84](https://github.com/daviduhden/openi2pd/actions/runs/50860509179) |

The earlier BUILD-041 qualification fix compiled; it did not validate the
downstream suites. No sanitizer runtime trace, crash or OOM was produced by
the compile stops. MSVC completion, strict-warning permutations and future
Android signing coverage remain open.

## December 23, 2026 multi-distribution packaging continuation (static)

This continuation adds `docs/packaging/` (Debian/Devuan/Ubuntu, AppArmor,
Arch, Artix, Pacman, Fedora, Atomic/bootc, SELinux, Homebrew,
reproducibility, compatibility and init-system index), Arch/Artix
`PKGBUILD`/`.SRCINFO` recipes and metadata-updater support, and updates
preserved-path, container and OpenBSD packaging behavior. The following
regressions/risks were identified from read-only manual run evidence and
static review; all corrections remain **Implemented / static**, **Pending CI
compilation** and **Pending CI tests**. No local compiler, package build,
service manager, VM, AppArmor/SELinux enforcing, lintian/autopkgtest,
makepkg/pacman or workflow dispatch was performed.

| ID and evidence | Cause and affected files | Correction and required regression |
|---|---|---|
| PKG-030, historical CI `51415543068` | Fedora RPM build stopped on a missing `pkgconfig(systemd)` BuildRequires; SELinux module compilation failed on `portcon` syntax; the Mock rebuild timed out with exit 137; the Fedora Atomic VM lane lacked `/dev/kvm` on the hosted runner while the Cloud VM was not independently reached after the build failures. | Align the Fedora specs' BuildRequires/scriptlets and policy source, pin bootc digests under `pinned_images`, reconcile KVM/TCG through the explicit `atomic_tcg` input, derive Cloud boot timeouts from acceleration, increase Mock timeout with container log capture and explicit no-RPMs diagnostics, preserve `%selinux_modules_install` status and avoid destructive source-tree bzip2, and require fresh Fedora 44/45/Rawhide container, Mock, SELinux compile, Cloud VM and bootc/rpm-ostree runs. Do not claim Fedora policy compliance for the prebuilt static RPM; static bundled notices/SPDX provenance remain pending. |
| PKG-031, historical CI `51415543679` | Homebrew formula validation failed with seven formula style offenses; bottles were not published. | Apply the formula style corrections statically, keep the workflow Linux x86_64/arm64 and artifact-only, validate the tap copy with `--tap-formula`, require canonical i2pd paths, and require a fresh `brew style`/audit/source-install/test/linkage run; no bottle or macOS claim. |
| PKG-032, historical CI `51415564251` / `51415562961` | Service-contracts SELinux checker hit a CMake regex error in `51415564251`; Agent Skills Perl::Critic inventory failed in `51415562961`. | Correct the source checker/inventory statically and require fresh `service-contracts`/`skills-static` runs; do not treat the historical metadata success `51415543404` as validation of these lanes. |
| PKG-035, static packaging remediation | Inventory checker expected stale `openi2pd.conf`, flat static license and `dh_installtmpfiles`; AppArmor validation expected `@include`; Debian manifest check rejected the TUI profile; Homebrew accepted noncanonical paths; packaging metadata patch omitted new files; stable v4.1.0 source lacks SELinux files; Debian/Arch helpers wrote root-owned outputs and had mode/validation gaps. | Correct checkers/fixtures and workflows, align Debian 4.1.0-2 helper behavior (`dh_installsystemd`, direct sysusers, `dpkg-statoverride`, collision-safe preinst, nonrecursive purge, `Files-Excluded`), add Ubuntu 26.04/Devuan autopkgtest/Arch-Artix git lanes, update AppArmor profiles/rules/docs and pin bootc digests. All remain Implemented / static pending fresh manual CI; never synthesize run results or a new release checksum. |
| PKG-033, static review | Common packaging needed cross-distribution docs, preserved `i2pd` identifiers, no `/etc/openi2pd` migration, AppArmor router/TUI profiles, Arch/Artix pacman recipes without mandatory systemd, dinit variant, reproducibility limits and a compatibility matrix. | Add the documentation/matrix, Arch/Artix recipes and update metadata updater; validate with `check-doc-links.pl`/`check-doc-nav.pl`, package metadata `--check`, `check-packaging.cmake`, `check-services.cmake`, `check-selinux-policy.cmake` and clean-chroot/VM package/init/service/update lanes. |
| PKG-034, static review | Docker runtime created the account/data directory without dedicated group/private mode; static Debian `package.sh` used unconditional `date -R`; OpenBSD PLIST needed root-owned read-only `subscriptions.txt` with `_i2pd` `0700` state authority; sysusers/tmpfiles basenames should match `i2pd.conf`; static packages may omit AppArmor/SELinux policy. | Apply container group/0700/root-owned-config/umask-077/`chdir` changes, `SOURCE_DATE_EPOCH`-aware changelog date (default remains wall clock when unset), OpenBSD PLIST sample ownership, `i2pd.conf` naming alignment and a pending decision for static-package security policy; test package/container import, OpenBSD `pkg_add`/rc.d and no AppArmor/SELinux parity claim. |
| PKG-027/PKG-028/PKG-029 reconciliation | `PKG-027` duplicate `update-rc.d` was traced to the static package's explicit call plus `dh_installinit` and removed, while the `i2pd-tools` split decision and AppArmor/port validation remain open. `PKG-028` static postinst quoting/phase fixes are present; Alpine image digest/repository snapshot pinning remains open. `PKG-029` tmpfiles mode re-application still conflicts with postinst upgrade mode preservation; the Debian package avoids the upgrade-time helper reset by installing tmpfiles directly, while boot-time `systemd-tmpfiles` still reapplies `0700`. Arch/Artix package hooks may reset administrator log-dir mode on reinstall/upgrade, so the Arch helper separates pre/post state checks instead of claiming unconditional preservation. | Keep the rows partially open/pending as appropriate; require Debian lifecycle/static-package tests, reproducible pinned static images, and an explicit decision/test for directory mode policy before closing. |

## December 24 package and Homebrew run follow-up

Earlier-SHA manual runs exposed packaging-specific failure causes that
were corrected statically and then re-run:

- Debian derivative containers `51496073652` passed Debian and Devuan
  rows, but Ubuntu 24.04/26.04 failed `debian/tests/smoke` because the
  official Ubuntu image's `/etc/dpkg/dpkg.cfg.d/excludes` suppresses
  `/usr/share/doc` extraction while dpkg still records ownership, and
  Ubuntu 26.10 lintian reported zstd `.deb` members as malformed.
  `contrib/ci/debian-derivative-test.sh` removes the disposable
  container's exclusion list before package installation, and
  `debian/rules` passes `-Zxz` to `dh_builddeb`. Fee commit
  `51500651879` then passed all Debian directions and Ubuntu
  24.04/26.04/26.10 rows, including smoke and reinstall checks.
- Homebrew Linux formula validation `51496086533` refused the untrusted
  local tap, `51500664853` failed `Homebrew::Service` because it does
  not delegate `opt_share`, `51503138223` passed style, audit, source
  install and `brew test` but `brew linkage --test` reported the
  undeclared indirect `zlib-ng-compat` dependency, and `51507610301`
  checked only `maxdepth 1` for `.crt` files although trust anchors live
  in `certificates/reseed` and `certificates/family`. The formula trusts
  the validation tap, passes the certificate path via
  `opt_prefix/share/i2pd/certificates`, declares `zlib-ng-compat`, and
  the workflow checks trust anchors recursively;
  `check-packaging-inventory.pl` and its fixture now require the same
  Linux Homebrew zlib provider. This earlier pending status is superseded
  by the final `79cf34a95` matrix (`51614061005` passed x86_64/arm64;
  `51612713299` arm64 transient SIGILL passed on rerun).
- Floor `system OpenSSL 3.0` jobs on `cec2197fc` (`159173035034`,
  `159173035039`) passed all runtime tests but failed
  `tools-inventory-static` under Ubuntu CMake 3.28 because a standalone
  `cmake -P` script has no `cmake_minimum_required()` policy floor and
  parsed `IN_LIST` as arguments. `tests/check-tools-inventory.cmake` now
  sets CMP0057 NEW explicitly; the clean-group worker rerun passed all
  eight cases once CTest selection was reached (`cec2197fc` Validation
  `51503115252` all sanitizer jobs succeeded).
- Linux OpenSSL 3.x `51507566625` on `60c572f71` passed its runtime
  suite and clean-group rerun but failed `perl-packaging-inventory`
  after the formula moved to `zlib-ng-compat`; the inventory checker was
  corrected in `2f03deae6`. The final native, Android, OpenBSD, Windows,
  sanitizer and packaging matrices on `79cf34a95` passed (see the table
  below); historical runs remain attributed to their own revisions.
- Manual Security run `51500687170` failed dependency-review with Bad
  Request because its base-ref input was a malformed 39-character SHA
  (`e2bb96a45ff46f0c0e64b72ffbb5e1ebcac51ca`, missing the `c` after the
  9-character prefix), not because the API rejects full 40-character
  SHAs. The actual 40-character commit is
  `e2bb96a45cff46f0c0e64b72ffbb5e1ebcac51ca`; full-revision Security
  review passed on `79cf34a95` (`51612745096`), while earlier short-SHA
  dispatches (`51503161409`, `51507630509`, `51510822258`) also
  succeeded. Validate the exact revision string before dispatch and
  do not diagnose this as a 40-character API failure.
- Fedora `51503147300` (on `cec2197fc`) exposed three packaging failures:
  Fedora 44/45/Rawhide RPM builds failed `BuildRequires` for
  `pkgconfig(systemd)` despite `systemd-devel` because Fedora 44+ ships
  `systemd.pc` in `systemd`; SELinux policy compilation rejected
  `typeattribute` from `logging_send_syslog_msg` inside `tunable_policy`;
  and the Mock rebuild spent 76 minutes compiling before hitting the same
  SELinux error. `b988e1160` adds explicit `BuildRequires:
  pkgconfig(systemd)` to both specs and helper, replaces the tunable
  syslog interface with explicit gated AF_UNIX allows, and updates
  SELinux contracts/docs. The earlier pending Fedora run was superseded
  by the `79cf34a95` Fedora `51612645099` matrix pass below (RPM/Mock/
  SELinux compile, with 211 selected = 203 passed + 8 capability skips).
- Artix `2f03deae6`/`51510793568` failed `openi2pd-dinit` and the other
  init recipes with unresolved `openi2pd` runtime dependency because the
  split base package is built in the same container run but not yet in
  the pacman database. `cdd970f92` passes `makepkg --nodeps` while
  keeping explicit build-package installation, `.SRCINFO` comparison,
  namcap and combined `pacman -U` validation; the subsequent
  `79cf34a95` Arch/Artix run `51612639313` passed all ten rows.
- Reproducibility `2f03deae6`/`51510797868` (and `2f03` AppArmor job
  `159198888848`) proved every `.deb`, `.ddeb`, `.dsc` and source
  tarball byte-identical; only `.buildinfo` differed in wall-clock
  `Build-Date` and `.changes` in the embedded buildinfo checksum.
  `reproducibility-compare.sh` now excludes those metadata files and
  compares actual binary/source package artifacts; AppArmor/reproducibility
  run `51612724948` passed on `79cf34a95`.
- `451da84c2`/`51523736281` Fedora RPM builds compiled and installed on
  44/45/Rawhide but failed `%check` in exactly three legacy DSA-SHA1
  fixtures (`test-routerinfo-java213-parsing`,
  `test-netdb-router-admission`, `test-ssu2-control-plane`, all logging
  `DSA signing failed`). Fedora's OpenSSL crypto policy sets
  `rh-allow-sha1-signatures = no`; both specs now create a temporary
  `OPENSSL_CONF` including `/etc/ssl/openssl.cnf` with
  `rh-allow-sha1-signatures = yes` scoped to `%check`. The Mock rebuild
  and final Fedora matrix passed on `79cf34a95` (`51612645099`), with the
  corrected 203 passed + 8 capability-skip count.
- Arch/Artix `2f03deae6`/`51510793568` and `8fa304004`/`51521989431`
  failed at `missing filtered documentation license` after a successful
  package build/install. Official Arch/Artix container images apply
  pacman `NoExtract` to `/usr/share/doc`, `/usr/share/man` and
  `/usr/share/info`; the helper now verifies those package-owned paths
  through pacman's file lists while checking other installed payload on
  disk, and fixes its portable ERE shell-shebang check that previously
  skipped `sh -n`. The `7f7592909` run (`51536425682`) validated six rows
  through complete build/install/reinstall/upgrade/remove/init checks
  (`artix-s6`, `artix-git-s6`, `artix-dinit`, `artix-git-dinit`,
  `artix-git-runit`, `artix-git-openrc`); the remaining four rows
  (`arch`, `arch-git`, `artix-openrc`, `artix-runit`) reached the second
  (dotted-pkgrel upgrade) full rebuild and hit the 2-hour container
  timeout with exit 124. A follow-up run `68ec17f44`/`51560936081` with a
  3.5-hour budget completed all eight Artix rows successfully, while the
  two Arch Linux systemd rows (`arch`, `arch-git`) hit exit 124 during
  the upgrade rebuild at 3.5 hours. The upgrade package now skips the
  repeated test build (`--nocheck` plus rendered `BUILD_TESTING=OFF`,
  keeping the installed payload identical) and the container/job budget is
  4.5/5 hours. Follow-up run `e6262ba96`/`51595417244` exposed three
  fixture/environment issues: init-only PKGBUILDs lack `BUILD_TESTING=ON`
  (condition the replacement on its presence), several Artix rows hit
  transient mirror download failures (bounded `pacman_install` retries),
  and Arch Boost.Asio 1.92 did not complete chained `AsyncClose`→`Close`→
  `Terminate` posts in one `poll()` (all tests now drain ready handlers in
  a bounded loop via `tests/io-context-drain.h`). Arch/Artix run
  `51612639313` passed all ten rows on `79cf34a95`.
- Fedora `7f7592909`/`51536441751`: the Mock rebuild succeeded (211
  selected tests: 203 passed + 8 capability skips, and all RPMs built),
  and Fedora 44 build/check selected the same split before the helper
  failed on rpmlint errors (`use-of-RPM_SOURCE_DIR`,
  `logrotate-log-dir-not-packaged`, technical spelling terms) and a grep
  misuse that treated the spec text as a filename. Fedora 45/Rawhide hit
  the 75-minute container timeout during concurrent LTO builds. Static
  follow-up derives the checksum directory from `%{SOURCE0}`, adds
  `contrib/rpm/i2pd.rpmlintrc` passed with `--rpmlintrc`, fixes the grep
  here-string, and raises the RPM job and container timeouts. Follow-up
  run `9d41ebab5`/`51552599404` passed the complete Fedora 44 and 45
  RPM/rpmlint/payload checks with 211 selected (203 passed + 8 capability
  skips; no clean-group rerun); rawhide rpmlint 2.10 downgraded technical
  spellings to warnings and reported the now-unused spelling filter as
  `E: unused-rpmlintrc-filter`, while Mock hit the 6000 s container
  timeout during concurrent LTO. The specs now avoid those technical
  spellings in summaries/descriptions, `i2pd.rpmlintrc` keeps only the
  runtime logrotate filter, and Mock uses the same 12600 s/300 min budget.
  The final Fedora `51612645099` run passed on `79cf34a95`.
- `8fa304004`/`51521985153` passed AppArmor and both Debian package
  reproducibility comparisons after excluding `.buildinfo`/`.changes`
  wall-clock metadata; all actual package and source artifacts matched.
- `2f03deae6` passed the complete native Linux/OpenSSL 3.x/OpenSSL 4.x
  (except packaging-inventory later fixed), OpenBSD, Windows, Android,
  Validation, Packaging (except inventory), Debian derivatives,
  Homebrew, Security, TSan, Agent Knowledge and Packaging metadata
  runs; `b988e1160` passed the remaining native/Windows/OpenBSD/
  TSan/Debian, Packaging and Agent runs, and `8fa304004` passed the
  correctness/reproducibility lanes; the final Fedora/Arch/Mock evidence
  was subsequently validated on `79cf34a95` (`51612645099`/`51612639313`).

## Final December 24 validation on 79cf34a95

The complete default manual matrix on commit `79cf34a95` passed after the
Fedora/Arch-Artix/Asio-drain corrections. Exact run evidence:

| Workflow | Run | Scope / outcome |
|---|---|---|
| Linux | `51612661346` | Reduced no-BitTorrent build, component install/consumer package, Java interoperability with OpenSSL 3.x and 4.x; optional system OpenSSL 3.0 lane not selected |
| Linux OpenSSL 3.x | `51612666995` | gcc and clang full build/tests success |
| Linux OpenSSL 4.x | `51612672699` | gcc and clang full build/tests success |
| OpenBSD | `51612678445` | OpenBSD 8.0 build and tests success |
| Windows | `51612683882` | MSVC, MSYS2 Clang64 and compiled-manual jobs success |
| Android | `51612689906` | arm64/x86_64 build and unit tests success; opt-in API 29 UI and APK signing skipped |
| Validation | `51612695801` | Source API docs, Agent/skills static contracts, ASan/UBSan, UBSan, TSan and bounded fuzz smoke success; optional Perl quality skipped |
| TSan diagnostic | `51612701332` | Instrumented OpenSSL TSan success |
| Packaging | `51612650351` | Service contracts, service-install matrix including dinit, static musl, container image and Debian packages success |
| Debian derivatives | `51612707008` | Debian stable/testing/unstable, Devuan stable/testing/unstable, Ubuntu 24.04/26.04/26.10 and Debian stable upgrade lifecycle success; opt-in Ubuntu upgrade lifecycle and piuparts skipped |
| Arch and Artix | `51612639313` | All ten stable/git Arch and Artix OpenRC/runit/s6/dinit rows success through makepkg/namcap/.SRCINFO/pacman install/reinstall/upgrade/remove and static init checks; opt-in clean-chroot skipped |
| Fedora RPM/Atomic | `51612645099` | Fedora 44, 45 and Rawhide RPM builds, 211 selected `%check` tests (203 passed + 8 capability skips; no clean-group rerun), rpmlint, Mock rebuild and SELinux policy compile success; opt-in Cloud VM and bootc/Atomic VM skipped |
| Homebrew | `51614061005` | x86_64 and arm64 style/audit/source-install/test/linkage/services-info/layout success; earlier `51612713299` arm64 run had a transient `i2pd --version` SIGILL exit 132 before functional tests and passed on rerun |
| AppArmor/reproducibility | `51612724948` | AppArmor parse/static contract success; Debian two-build package comparison success with identical actual package/source artifacts |
| Packaging metadata | `51612719187` | Packaging metadata check success |
| Security | `51612745096` | Dependency review and SPDX SBOM export success |
| Agent Knowledge | `51612656071` | Agent and skills synchronization checks success |
| CodeQL | `51612638714` | CodeQL default setup success |

Skipped opt-in lanes (Android UI/signing, Linux system OpenSSL 3.0, Perl
quality, Debian piuparts/Ubuntu upgrade, Arch clean-chroot, Fedora Cloud/
bootc VM) and unexecuted runtime checks (package service starts,
Fedora VM installation, AppArmor/SELinux enforcing, bottle publication,
non-Debian binary reproducibility) remain outside this validation. The
matrix passed without the manual `warnings_as_errors` input, so it is not a
strict-warning-free build: first-party warnings `CW-DEC24-01..05` and
external packaging/toolchain diagnostics remain recorded in
[COMPILATION-WARNINGS.md](../ci/COMPILATION-WARNINGS.md). The follow-up
packaging commit `d58a7106c` failed Service contracts on the pinned status
token (`51632966667`, job `159596589372`); `baefe79ca` restored it and
Packaging `51635681118` passed.

The coordination-policy commits that follow (`75e774327`/`491cd7b95`/
`a5361a4e0`) are not purely documentation-only relative to `79cf34a95`:
they change `.agent-knowledge-validator.toml`, `.agents/skills/**` and
`tests/check-agent-skills.cmake` (new 19-skill inventory and coordination
contracts) plus AGENTS/tracking/testing prose. No manual matrix is recorded
on `a5361a4e0`; only push-triggered CodeQL default-setup run `51639288238`
completed successfully there. Do not claim `a5361a4e0` or the uncommitted
B1-B17 worktree fixes were validated by the `79cf34a95` matrix.

## Manual CI triage continuation (2026-12-24, static)

GCC-only test-source failures and warnings exposed by OpenSSL-branch runs
(`CE-094`..`CE-099`), interop harness and mixed-router failures
(`TF-994`..`TF-996`), and reduced-build fixture/timeout failures
(`TF-997`..`TF-1002`) were corrected through `0ab2d8347`. Interop jobs
`159735784358`/`159735784371` on `3968f3cd1` run `51674845295` passed after
decoded staging and Java CRT signing fixes; mixed-router and full matrix
evidence remain pending final manual CI. No local build or test ran.

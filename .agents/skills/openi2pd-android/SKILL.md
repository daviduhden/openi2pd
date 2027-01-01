---
name: openi2pd-android
description: Use when changing the openi2pd Android app, Java 25 build, Material Views UI, RouterService lifecycle, JNI bridge or Storage Access Framework torrent storage.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd Android

Keep TorrentControl.importTopic aligned with TorrentTopic.h. A pasted
legacy topic requires the same preview as a bare hash. Preserve explicit
confirmation and keep intent filters independent of pasted input.

## Activate when

Use this skill for `android/`, JNI wrappers, the foreground service, Material
Views, status/log presentation, configuration, Quick Settings, reseed/log-level
parity and SAF document/tree torrent storage. Use `openi2pd-torrent` for engine
semantics and `openi2pd-build` for the shared native graph.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. Android is a Java 25
application on ART with `minSdk 29`; no JDK is bundled in the APK.

The permanent `Modern language utilization policy` applies here as well. Use
records, sealed types, exhaustive pattern switches, text blocks, functional
interfaces, generics, streams/collectors and `Optional` where they clarify the
model. Java 25 source features are not proof that a library API exists on
API 29+; virtual threads, scoped values and structured concurrency remain
guarded. Read [`../../../docs/android-java25.md`](../../../docs/android-java25.md)
for the source/class-file/runtime distinction.

## Inspect first

- `android/app/build.gradle`, `android/build.gradle`,
  `android/gradle.properties`, wrapper properties and
  `android/tools/java25-probe/check-config.sh`.
- `android/app/src/main/java/dev/uhden/i2pd/router/` — `RouterCommand`,
  `RouterService`,
  `RouterRepository`, `RouterViewModel`, `DaemonWrapper` (including
  `DataDirPolicy`), `I2PD_JNI`, `RouterConfigStore`, `TorrentControl`,
  `TorrentSaf*`, fragments/activities.
- `android/app/src/test/java/dev/uhden/i2pd/router/RouterDataDirPolicyTest.java`
  covers the pure-JVM data-directory policy; Android `Context` and real device
  storage behavior remain separate manual checks.
- `android/app/src/main/cpp/` — `i2pd_android.cpp`, `DaemonAndroid.*`, JNI
  header, `CMakeLists.txt`; `android/app/src/main/aidl/`.
- Resources under `android/app/src/main/res/` and tests under
  `android/app/src/test/` and `android/app/src/androidTest/`.
- [`../../../docs/android-modernization.md`](../../../docs/android-modernization.md)
  and [`../../../docs/android-java25.md`](../../../docs/android-java25.md).

## Reference sources

- [`../../../docs/android-modernization.md`](../../../docs/android-modernization.md)
  — toolchain, presentation architecture, service lifecycle, UI and SAF.
- [`../../../docs/android-java25.md`](../../../docs/android-java25.md) — Java 25,
  class-file/DEX evidence, API limitations and pending validation.
- [`../../../docs/android-jni-status.md`](../../../docs/android-jni-status.md) —
  snapshot/log JNI contract, threading and error behavior.
- [`../../../docs/torrent/saf-storage.md`](../../../docs/torrent/saf-storage.md)
  and [`../../../docs/torrent/storage-worker.md`](../../../docs/torrent/storage-worker.md).
- [`references/android-boundaries.md`](references/android-boundaries.md) —
  service/JNI/SAF checklist and test map.
- [`../../../docs/design/BRAND-GUIDELINES.md#android-material-3-expressive-rules`](../../../docs/design/BRAND-GUIDELINES.md#android-material-3-expressive-rules),
  [`DESIGN-SYSTEM.md#role-mapping-to-android-material-3-expressive`](../../../docs/design/DESIGN-SYSTEM.md#role-mapping-to-android-material-3-expressive),
  [`ICONOGRAPHY.md`](../../../docs/design/ICONOGRAPHY.md) and
  [`openi2pd-android-material-expressive`](../openi2pd-android-material-expressive/SKILL.md)
  — Android Material 3 Expressive brand/icon/appearance rules.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. Activity/Fragment/ViewModel/service ownership and lifecycle;
2. JNI calls, worker threads, lifetimes and error paths;
3. SAF document/tree grants, AIDL broker, Binder death/recovery;
4. Gradle/CMake/NDK configuration and CI steps;
5. unit/instrumentation tests and resource-policy checks.

Ask for exact Java/native paths and thread boundaries. Do not let them build,
run Gradle, install an APK or run a device test.

## Parallel implementation

- Split UI, service/state, JNI and SAF broker by independent files. Do not edit
  `build.gradle`, the JNI CMake graph or the AIDL contract concurrently without
  coordinator review.
- Torrent engine behavior belongs to `openi2pd-torrent`; Android owns the
  Java-facing control surface and SAF adapter.
- Keep UI presentation changes separate from service/JNI lifecycle changes.
- Do not let two agents edit `RouterService`, `DaemonWrapper` or the AIDL
  interface at the same time.

## Conventions

- Apply the [source documentation policy](../../../AGENTS.md#source-documentation-policy)
  to lifecycle, main-thread, JNI and Binder/SAF resource ownership contracts.

- Keep Java source/target 25, exact JDK 25 toolchain, Gradle JVM >=25, AGP
  9.4.1, compile/target 37, `minSdk 29` and NDK r30 unless a deliberate
  toolchain task updates the whole matrix.
- Use explicit assignment for Gradle-generated Groovy property setters.
  Keep real DSL methods such as `abiFilters` and `include` as calls.
  Update literal pin checks in `android/tools/java25-probe/check-config.sh`
  alongside syntax changes. Trace a plugin-facing deprecation to its caller
  before changing an unrelated app property.
- The APK contains ART-executed DEX, not a JDK. Do not add a JDK, V8, QuickJS or
  a runtime download.
- Keep Material 3/Views/Java; no Kotlin/Compose migration unless explicitly
  requested.
- Activities/Fragments observe immutable state; the service owns native
  lifecycle, no JNI on the main thread. Use one worker executor for status/log
  polling and graceful stop.
- Keep RouterService, BootUpReceiver and I2PdQSTileService in `:router`.
  Only this process may open the run-state preferences in production.
  MainActivity keeps its permission hand-off in `router_presentation`.
  FirstLaunch must recheck the service's durable state at dispatch time.
  Do not read a UI-process copy of the router-running flag.
- SAF uses provider URI authority. Never manufacture a filesystem path, copy
  the whole tree or add unrestricted staging. Use exact document/tree
  capabilities, persist grants, rehash existing pieces and fail closed on
  unsupported seek.
- Keep the separate-process AIDL broker non-exported; use generation fencing
  for Binder death/rebind and do not replay ambiguous writes.
- Remove pre-API-29 compatibility branches and legacy launcher fallbacks when
  touching resources.
- When Lint flags resources or layout variants, inspect every locale and
  qualifier, accessibility description and actual resource reference before
  editing. Preserve brand vector geometry and intentional compact/wide
  layouts. Keep any `tools:ignore` narrowly scoped to the specific view.
- An ABI filter warning requires a complete native dependency prefix and
  artifact path, not an extra ABI filter alone.

## Known issues and decisions

- Material expressive brand (2027-01-01, static): use the canonical OpenI2Pd
  palette/icon families (`assets/branding/symbol*.svg`,
  `assets/branding/icons/app/openi2pd-*.svg`, `icons/scalable/*.svg`,
  `icons/monochrome/*.svg`) for adaptive foreground/background, API 33+
  monochrome/themed launcher, splash plate, toolbar/About lockup, monochrome
  notification and Quick Settings tile icons, shortcuts and store metadata.
  Current visible labels, dialogs/notifications/About/accessibility text,
  localized strings, store metadata and README/docs prose use exact `OpenI2Pd`;
  keep the Android application ID `dev.uhden.i2pd`, namespace/actions/style
  identifiers, existing `OpenI2Pd` technical identifiers (for example
  `OpenI2PdAndroid`, `ThemeOverlay.OpenI2Pd.*`, `Widget.OpenI2Pd.*`) and the
  frozen `open-i2pd` data-directory/log tag unchanged. Never global-replace
  lowercase `openi2pd`; historical records retain original spelling; keep the
  supplied vector wordmark/logo artwork and `logo-original.png` unchanged
  (terminal live-text marks and SVG accessible titles use `OpenI2Pd`). Keep
  system/light/dark/OLED/high-contrast/dynamic color behavior: high contrast
  overrides dynamic color, dynamic color retains brand accent and contrast,
  reduced motion disables optional animation/indeterminate indicators, font
  scaling/TalkBack/48 dp targets/3:1 contrast apply in all four locales. No
  runtime icon font, external font/download or legacy PNG mipmap fallback.
  Keep Fastlane title `OpenI2Pd`, sanitized current OpenI2Pd screenshots (no
  old purple i2pd web-console UI or private data) and treat editorial/store
  validation as pending. See `openi2pd-android-material-expressive`.

- Setup autostart reads/writes stay on `SETUP_IO` and catch runtime failures;
  deferred setup completion runs after the resume transaction through the
  main handler and `MainActivity.completeSetup()` reports acceptance before
  clearing pending state. Settings autostart reads/writes stay on `CONFIG_IO`
  with independent read/write generations, catch worker `RuntimeException`
  and executor rejection, restore/re-enable the row on failed writes and
  report localized read/change failures. `MainActivity.attachBaseContext`
  applies the saved night mode with
  `AppCompatDelegate.setDefaultNightMode(...)` before calling
  `super.attachBaseContext(base)`; never call `getDelegate()` before the
  AppCompat base is attached. `UiAppearance.prepare` applies overlays and
  dynamic color in `onCreate`. Every bundled `tunnels.d/*.conf` must stay
  commented out until explicitly enabled. Device validation still covers
  stopped-completion resume, rotation, Settings failure paths and cold-start
  theme ordering. About's exported-component check accepts only signature or
  signatureOrSystem base permissions; `PROTECTION_FLAG_PRIVILEGED` never
  upgrades a normal/dangerous permission. SAF open/write admission separates
  declared length from verified provider extent and must not truncate after
  cancellation or leak a creation token; cover those cases with the SAF JVM
  fixtures and device providers.
- Fastlane store metadata keeps `en-US`, `es-ES`, `ru-RU` and `zh-CN` title,
  short description and full description fixtures under
  `android/fastlane/metadata/android/`; keep the exact product title
  `OpenI2Pd`, list those fixtures in `docs/file-headers.md`, and treat
  editorial review plus store validation as pending until manual release
  work.

- Keep the five navigation destinations synchronized with the bottom bar,
  landscape rail, width resources, saved back stack and tests. More owns
  secondary screens. Keep the retained incoming torrent outside saved
  instance state. Apply capture protection to dialogs as well as activities.
  Logs, Address book and Runtime administration hold a view-owned private
  claim through `UiAppearance.acquirePrivate`/`releasePrivate`; keep acquire
  and release paired with view creation/destruction and never clear a claim
  owned by another visible screen. A theme change must preserve the open
  configuration draft. Test with TalkBack, large text, split screen, high
  contrast and reduced motion.
- Use `UiFactory` for programmatic hierarchy and state: status/supporting/
  error text, section headings, empty states, loading rows, bounded fields
  with inline `TextInputLayout` errors and danger buttons using error roles.
  Keep technical protocol tokens in `translatable="false"` resources where
  needed and translate user-facing controls in all four locales.
- Settings restart admission uses `SettingsRestart`: token, resumed,
  not-state-saved, view and router checks authorize the prompt; defer while
  an editor is closing and never stack restart dialogs. Switches and list
  choices follow the same path. `HostsExportFilter` must emit the exact
  `HOSTS-EXPORT <a|f|u> <primary|all> <prefix>` command from the structured
  controls, and `TorrentInputPolicy` validates page numbers and UTF-8-byte
  filter bounds before sending IPC. On Android 17+ expose local-network
  permission status, re-request and app-settings recovery from Settings
  without weakening the manifest permission or foreground-service rules.
- Review `UiWindowLayout` and `UiPanes` together. Match the Java
  callback adapter to the pinned `window`, `window-java` and
  `window-testing` versions. Keep callbacks activity-scoped, physical
  fold bounds in window coordinates and margins in logical start order.
  Keep the More list and current fragment stable on a pure resize.
  Check Back from a tool entered at Home as well as More. Clear
  fold bounds on registration when a display can change while stopped.
  Check no events, activity restart, delayed callbacks, a folding phone,
  large text, a visible IME and the posture test in
  `MainActivityNavigationTest`. Do not equate reported width with a
  separating hinge or synthetic events with device evidence.
- Review `AdminReply` against `BuildAdminCommandResult`, especially
  `ADDRESS-CAS` and `PRIVATE-BIND`. A substring cannot confirm a write.
  Retain the checked frame size, action, code and result. For torrent
  operations separate snapshots and magnet previews from write receipts,
  require the original tunnel and cover imports via SAF as well as Binder.
- `RouterControlOp.TREE` carries a numeric tunnel index and five strings
  (tunnel name, infohash, URI, transfer ID and positive list revision).
  Check the named row again after the picker. Require the exact native
  ticket, ID and revision to prepare a paused row before accepting
  the tree. Recheck completed metadata before resuming the selected
  tree, including after a partially failed provider update. A paused
  magnet without metadata resolves storage on admission.
  Hold the command slot and the native
  grant writer through provider completion. Always release the matching
  ticket in `finally`. Grant changes invalidate prior deletion reviews.
  The native disk job retires the mapping after successful cleanup. A
  fragment callback may disappear and cannot release authority.

Treat only -1 as stream EOF. Check progress against the requested
chunk before copying bytes or updating counters, including after a
valid prefix. During asset installation, keep one directory snapshot,
preserve operator files, and publish the exact version marker only
after all trees succeed. Test interrupted extraction and certificate
links with BundledAssetsTest and repeat on API 29 storage.

Only in approved CI, repeat clang-format in dry-run mode after formatting. Long
concatenated regex and message literals may wrap again on a second
pass. Check method signatures across line breaks in native source
contracts. Keep declarations, generated JNI header signatures and bridge
consumers synchronized. Leave regeneration to approved CI.

Bound the physical SAF creation queue separately from the creation
registry. A canceled owner can free its slot while its closure remains
queued. Require rejection without running provider work on Binder.

AIDL array parameters require direction even for strings and primitives.
Check each creation input against the broker implementation. Array return
values have no direction qualifier.

- SharedPreferences can expose edits in memory before commit returns.
  Exercise failed replacement and detach while readers query cached
  roots. Check local handle membership under the payload lock before
  entering JNI, independently of numeric and broker generation checks.
- Check the dev/uhden/i2pd root in every source set and the Java 25
  probe. Match the router suffix in JNI, Binder, XML, shrinker rules,
  reports and test fixture producers. Keep existing Intent tokens.

- Resolve rating labels once per dialog before calling setText. A
  conditional that mixes a resource ID with a String cannot select
  an overload. Check both draft restoration and nested selection.

- Check manifest assertions against the public SDK for the oldest
  device. Read the foreground service mask from ServiceInfo through
  getForegroundServiceType() and guard newer bits by API level.

- Build Tools 37.0.0 `aapt2 dump badging` reports the minimum API as
  `minSdkVersion:'29'`, and `apksigner verify --print-certs` labels the
  certificate as `V3.0 Signer: certificate SHA-256 digest:`. Pin signer
  checks to those labels instead of the older `sdkVersion:'29'` or
  `Signer #1 certificate SHA-256 digest:`; keep package, version, ABI,
  API and expected-certificate checks on both the unsigned and signed
  APK.

- With `privsep.reseedverifier`, exercise a real bind and role
  handshake before daemon startup. The SU3 service alone uses an
  isolated UID. Bind each archive separately. Verify operation,
  generation, offset and count through the final FINISH reply, even
  for an empty batch. Confirm a broken transaction cannot expose any
  candidates or trigger core ZIP extraction. Recheck the envelope
  with the pinned public key in the worker and keep final RouterInfo
  admission in netDb. Use `Su3ProtocolTest` for torn transactions
  and `Su3VerifierDeviceTest` for actual Binder/JNI extraction.
  The latter never publishes the synthetic archive to netDb.
  Native JNI attachment is limited to the paired `SafEnv` and
  `AndroidReseedVerifier::Extract` scopes; neither destructor may attach,
  and `check-control-security.cmake` pins both attach/detach pairs.

- For numeric Android format arguments, give a switch expression
  an explicit integral target before the varargs call. A switch
  passed directly to `getString` can inherit `Object` and trigger
  StringFormatMatches once per locale for a single call site.
  Keep the integer resource and check the period mapping in
  `RouterStatusParserTest`.

- For optional application tunnels, trace `app-route` through
  `RouterControlOp`, JNI and `ClientContext::ApplicationRouteTicket`.
  Bind the exact kind, local port, remote port and destination on both
  sides of numeric loopback connect with `Proxy.NO_PROXY`. A saved
  profile, inventory row or previous generation cannot authorize I/O.
  `ApplicationTunnels` reuses profile, save and retire. Offer a fresh
  draft or an exact recipe with its current ID and revision. Never
  overwrite a custom profile, silently reload or retry an uncertain
  write. Review `ApplicationProfileTest` and all four catalogs.
- For IRC, require a single-use `bindIsolatedService` instance per
  generation. Follow `IrcClient`, `IIrcSession`, the private service,
  `IrcNative`, `IsolatedSession` and `IrcWire`. A new read precedes a
  selection check. Reject a partial line or pending protocol output
  before admitting a command. Acknowledge one whole line per exchange.
  Bind each PRIVMSG and NOTICE to the local decision, verb, target and
  text even without a new snapshot. Invalidate edits on CASEMAPPING.
  Preserve nickname, target, phase and policy fences
  through the two editors. Keep 32 visible events, one command and a
  bounded snapshot queue. Reject protocol frames before writing any
  bytes. Do not retain chat drafts across selection or foreground loss.
  Share secure window claims with mail. Check both APK splits with and
  without IRC, then cover service retirement on API 29 and current ART.
- For Android mail, keep the Postman mapping warning and session
  opt-in. Clear credentials and retire jobs on stop. Check task and
  window identity before accepting replies. Pin UIDL selections to the
  listener and recheck them before retrieval. Keep Bcc envelope-only.
  A confirmed SAF text document never grants a path or a permanent
  capability. `MailMessage` projects HTML only through the bounded plain-text
  `MailHtml` path (never a WebView/renderer), retains only safe bracketed
  links and prefers plain text over HTML regardless of part order. Reply All
  copies only validated visible To/Cc recipients and requires the current
  account to be visible; SMTP prefers AUTH LOGIN and uses AUTH PLAIN only
  when advertised, accepting RCPT 250/251/252. Keep RFC 2231 named-part
  handling bounded. Check `MailMessageTest`, `MailProtocolTest`,
  `MailLifecycleTest` and `MailDocumentTest` plus provider cancellation
  on API 29 and rotation before and after the SMTP final marker.
- Android IRC decodes the native `INVITE` event through `IrcClient.Kind`,
  the isolated wire ordinals and `IrcPresentation`/`IrcViews` without
  exposing host metadata; keep `irc_invited` and `mail_reply_all` in all four
  locale catalogs and use caller-runs close tasks so retired channels cannot
  leak descriptors. Because `+` and `!` are valid extended channel prefixes,
  `/mode` must not strip `+o`/`-k` style mode flags as channel targets before
  validating `peer`/mode operands, while retaining channel-only queries such
  as `/mode #room` and bare `/mode`.

- Check HTTP compression reviews through both Binder and JNI. The
  built-in proxy alias `main` is read-only. Submit the returned ticket
  for a change and require an exact ticket match on a tunnel row. Keep
  uint64 byte counters as canonical decimal strings through display.
  Test the upper boundary, overflow and refused alias writes in
  `RuntimeAdminPolicyTest`.

- Check lambda parameters against the enclosing dispatch locals in
  RouterControlEndpoint. The shared Boolean callback named `ok`
  emits numeric flags. Document export uses dedicated text outcomes
  and must keep its own distinct parameter name.

- Android About displays verified membership separately from the next
  start reference. Admit only FAMILY-SAVE through REVIEW, never a live
  membership mutation. Recheck the saved name after confirmation, and
  retire prompts and callbacks on disconnect or view destruction.

- Accept either three live rate pages or five including both
  optional archive intervals. Preserve missing slots through JNI,
  RouterStatusParser and RouterControlCodec. Expose all three rates
  as text for each long interval. Never restore archived chart
  values into the rolling live sample buffer.

- Every router bind attempt has its own ServiceConnection. On disconnect
  clear both LiveData values and the retained log filter source. Android
  may reconnect that same binding before its watchdog expires. A retired
  connection must ignore late callbacks even during the next handshake.
  Reattach WATCH only and fail pending commands once. Check injected
  DeadObjectException separately from real remote process death.

- Hosts document transfers keep picker authority in the view generation
  and derive the native owner from the admitted Binder session. Binder
  may select a temporary content URI but cannot supply a native owner
  tag or raw chunk verb. Keep descriptor operations on the SAF worker,
  require regular files and empty export targets, and verify exact
  sizes before reporting success. Device coverage must include revoked
  grants, stale sessions and a provider ignoring cancellation.

- For bare torrent hashes, use TorrentControl.bareInfoHash on
  the exact field value before wrapping it in magnet syntax.
  Keep discovery confirmation under the original tunnel and
  dialog epoch. Never treat a URI with tracker parameters as
  a bare-hash preview or put its full value in a warning.

- For address details preserve the selected hash through the
  REVIEW allowlist, JNI dispatcher and note dialog. Treat the
  unsigned revision as a decimal string. Keep the dialog secure,
  disable state saving, autofill, content capture and personalized
  learning, and reject malformed UTF-8 by round trip. Check both
  RuntimeAdminPolicyTest and RouterControlCodecTest when changing
  the private detail format.

- Keep absolute file marks through page changes of the same
  revision. Clear them on a new selection session. Confirm the
  scope before applying to a parent folder, sending one index
  instead of the truncated display label.

- Tracker edits bind one slot to the tracker page revision.
  Leave the URL input blank for primary or tier changes. The
  rendered label can hide an original path or query. Match
  detail.lastTrackerEdit to the submitted revision before reporting
  success and preserve pending when the observation window closes.

- The torrent detail check polls only while visible, at most
  once every two seconds after completion. Bind a reply to the
  dialog owner, instance policy revision, ID, hash and job. Ignore
  decreasing counters. Keep transfer completion distinct from the
  local verification fraction in the accessible text.

Gradle forwards both ABI prefixes to each CMake tree. Compare their
resolved paths for accidental aliasing before selecting the active ABI.
Check both debug and release logs for unused prefix warnings even when
the APK inventory passes.

Verify the unsigned arm64 and x86_64 splits independently with aapt2.
Stage them in different directories with their own digest manifests.
Keep the production signer bound to the exact arm64 artifact ID.
The universal output has a higher code than either split.

Follow SAF metainfo authority from the Binder request through executor
admission. A queued export can expire before its first provider call.
Keep one `TorrentSafTransfer.Export` per request and pin the client binding
from prepare through finish. Cancellation must prevent a new truncating
open while still allowing best-effort abort of a known handle on the same
binding. Never replay a lost open or commit. Extend `TorrentSafTransferTest`
for cancellation before dequeue, between calls, during a write and across
rebinds. Verify actual provider cleanup separately on a device.

- Exercise partial JNI status through the Binder codec. A list of
  the right size can still contain nulls when rates1..3 are missing.
  Keep the original positions and normalize absent pages to empty
  rows before writeUTF. Preserve gaps separately from measured zero.

- Keep display counts separate from editable values. Network policy and
  torrent limits accept ASCII decimal operands, so prefill them through
  `UiFormat.numericInput` and check both parsers under a locale with
  non-ASCII digits. For an exact import preview use `exactBytes` with
  the localized byte symbol. Scaling or narrowing the payload can hide
  the number of bytes an operator is asked to accept.

- For repeated AndroidX Fragment `RecursiveMethodVisitor` frames with
  rising CPU in Lint, trace callback cycles from view lifecycle methods.
  The visitor revisits a method along each distinct call path. Keep
  torrent list rendering in `TransferPageReceiver` after the request
  generation gate. Inlining it into `transfers` reconnects every row
  action and pagination callback to list creation. Keep observer
  registration in the fragment with its view lifecycle owner. Exercise
  `ListQuery` owner and stale-window checks before changing this split.

- SAM and I2CP policy comes from metric.3 and metric.4 after four queue
  rows in RouterSnapshot. Decode the unsigned rejection count without
  narrowing. Gate the validity window on TLS and live service state.
  A current leaf alone establishes neither chain trust nor reachability.

When adding a dashboard metric, keep `DashboardLayout.DEFAULT`, the direct
children of `dashboard_metrics` and the editor label table in identical
order. Keep retired IDs unavailable for reuse. Check old preferences in
`DashboardLayoutTest` and card-to-view mappings in `UiContractTest`.
Reorder only on setup or explicit edits to preserve TalkBack focus across
snapshot updates. Alerts and administrative controls stay outside the list.

The JNI review bridge has separate address, network and diagnostics
allowlists. Keep the primary and chosen label together for address
confirmation. A queued result requires refresh before another submission.

Keep NETDB-COUNTS exact and local to JNI. StatisticsFragment requests it
on demand. One entry beyond each 4096-row budget is the independent
truncation witness. Read RouterInfo atomics and GetLeaseMetadata, never
LeaseSet references after unlocking. Keep the seven type rows and five
publication-age columns synchronized with NetDbCounts and
RouterControlCodecTest. LS1 has no publication time. Check dropped
callbacks on view destruction, uptime rollback and service disconnect.
A successful UI inflation test does not verify a live Binder response.

OperationalMetrics publishes literal and indexed keys. JNI must consume
both as synchronous string views. Check both ABI builds when changing
the metric sink, since Java parser tests never instantiate the C++ adapter.

- Router memory samples run through the service control executor even
  when no Activity is bound. Keep the process role, current service
  owner and active run generation checks on the JNI hint and stop
  result. An ActivityManager low-memory warning can request trimming,
  but only an emergency in the native router requests shutdown.

- Display only bounded decimal groups from the native operational
  snapshot. Discard unknown queue bits and never substitute raw
  diagnostics for an absent counter.

For transfer settings, retain the original detail ID, hash, dialog owner
and revision through confirmation. Keep uploaded history as validated
unsigned decimal text so a saturated native counter stays readable.

- Parse the three aggregate traffic windows separately from live
  samples. Preserve gaps through chart rendering. Never restore a
  closed window into the live polling ring after view recreation.

- `TorrentControl.Page` validates the page bounds, continuation and
  every absolute index. A file dialog retains that page and the
  selected ID and hash. Do not fetch a fresh revision to retry an
  edit after `page.stale`, since the index may have changed owner.

- Keep `getTunnelServices` on the desktop protocol's `ServiceField`
  helper. Review JNI and TUI together when changing the 256-byte cap,
  UTF-8 clipping or pipe-delimited service row grammar.

- For session limits, capture the owned dialog before requesting
  `TORRENT-SESSION`. Recheck its tunnel binding on delivery and submit.
  `TorrentControl.SessionLimits` bounds all fields, including occupied
  slots, and builds the single JNI-allowlisted `TORRENT-LIMITS` edit.

- Route `detail.swarmSeed` through `UiText.torrentVerification` in
  the detail dialog. `TorrentRow.isComplete()` follows the rounded
  selection percentage and cannot establish full verification.
  Exercise missing and unfamiliar values in `LocaleResourceTest`.

- Verify both Android JUnit report shapes. Gradle writes one suite per
  file and instrumentation wraps the suites in a totals element. Check
  counts and testcase outcomes, including at least one executed case.
  Keep negative report fixtures beside the JVM workflow check.
  In the API 29 emulator lane, inspect the named SAF broker suite for
  actual retirement, replaced-control and rebind executions. Other
  suites can pass when Binder assumptions skip every broker case.

- Broker retirement instrumentation binds the non-exported debug fixture
  service in its own process. It inherits the production Binder and
  sandbox implementation while avoiding control replacement by the
  router's reconnecting client. Register a fixture-owned death recipient
  on the exact broker before its last unbind. The service connection
  removes its observer at unbind, so proxy liveness polling can miss
  confirmed process death.

- Retain exact resource qualifiers in Gradle and check packaged configurations
  in debug and release APKs. Source parity can pass even when filtering drops
  the region-qualified Chinese catalog. Run Material view inflation on the
  main thread in fixtures and observe asynchronous refresh readiness before
  attempting a single dialog action.

- Android Binder does not supply a caller PID to remote oneway transactions.
  Version 3 acquires the control endpoint synchronously, and cancellation
  requires the same endpoint captured when the operation was admitted.
  A replacement endpoint cannot inherit outstanding work by PID reuse.
  Local wire-flags assertions exercise the proxy. Delivery evidence needs
  actual cross-process cancellation and Binder death after retirement.

- Failed SAF authentication must distinguish a live Binder from an observed
  dead one. Retire a live endpoint and keep the writer fence until the death
  recipient or a negative liveness check confirms termination. A remote
  transaction exception alone does not authorize rebind.
- Recheck the absolute SAF payload deadline, interruption and binding after
  synchronous authentication. That IPC may complete after the caller's
  timeout, before the payload transaction has been admitted.

When successful Lint reports a Lifecycle patch, inspect official release
notes and move ViewModel and LiveData pins together with the dependency
matrix. A source pin update is pending Gradle/Lint/device evidence and
does not resolve intentional ABI coverage or AGP deprecation findings.


- Java SAF admission can complete after timeout, close or binding replacement.
  Guard remote results until exact local-entry/binding publication commits;
  stale results close/revoke through the captured original session outside the
  local monitor. Prepare callback objects before remote admission too: allocating
  a cleanup closure after obtaining the capability leaves an unwind gap. Advisory Future cancellation does not reclaim capabilities.
  Cover fallback after publication separately with local close and retain
  best-effort cleanup/device limitations instead of claiming provider rollback.

- A Java SAF handle is already remote authority before its native set entry
  allocates. Guard close until native insertion commits, with cleanup inside
  the live SafEnv/frame and bridge lifetime. Clear cleanup JNI exceptions while
  preserving the original C++ fault; source-order checks do not prove broker
  release under device/provider failures.

- SAF exact positional transfers share TorrentSafTransfer with JVM tests.
  Inject fragment counts, EOF/zero progress, cancellation and exceptions at
  that production seam; regular files cannot reliably force short syscalls.
  Authorization, descriptor ownership, deadline and write fsync remain in
  the broker. A false result does not roll back partially written bytes.

- Confirmation source contracts must retain both the captured ticket and
  complete readiness/admission predicate while allowing Java call wrapping.
  Negative controls must alter actual source before checking rejection.
  AGP-bundled D8/R8 provenance now has executed Java 25 probe evidence;
  device and explicit configuration-cache coverage remain separate.

- SAF source retention guards match formatter whitespace only around the
  constructor call, with document/path operands and new/Source token
  separation intact. Negative controls reject a root operand or merged token;
  charging an encoded URI must still precede retention of its Source.

- Java uses the explicit Language: Java document in .clang-format; do not
  apply the Cpp style or format generated JNI headers as Java-owned source.
  Review records, pattern switches and text blocks for preserved tokens and
  literals, and run a full Java formatter dry-run after any manual correction.


- The Java 25 standalone probe consumes writeJava25R8Classpath's container
  report from D8/R8 classes loaded by AppPlugin. AGP can bundle these classes
  without a separate Maven artifact; both must resolve to one canonical JAR. Search order in Gradle caches
  or SDK build-tools is not dependency provenance. A major-69 refusal by an
  older standalone R8 does not establish that AGP app dexing failed; inspect
  both steps and keep later skipped JNI/DEX checks pending.


- Derived branding vectors use exact hundredth-coordinate relative paths
  to stay below the reviewed 3000-character Lint limit. Run the read-only
  `android/tools/compact-vector-paths.pl` geometry/literal checker; its
  explicit `--write` mode regenerates only pathData from the canonical SVG.
  Preserve contours, evenOdd holes and group transforms. Mathematical
  geometry checks do not establish pixel-identical rendering on ART.
  ChromeOS Lint examines the literal arguments of both ABI selectors.
  Intersect each supported list with the same validated `i2pd.abis`.
  The main build must exercise both 64-bit splits without an injected
  single ABI. Check each vcpkg triplet in its own build step and select
  just its prefix by `ANDROID_ABI` in the JNI wrapper. The optional UI job
  still injects x86_64. Single-prefix local builds default to arm64.

- WrongCommentType is Android Lint, not Checkstyle. Restore only affected
  Javadoc openers when prose already carries links/block tags; preserve
  executable text, licenses and ordinary implementation comments. The
  source checker rejects hidden documentation tags on non-private APIs.

- DisplayText bounds presentation strings in UTF-16 units without cutting
  valid surrogate pairs. Reuse it in snapshot, log and error caps; preserve
  each caller's null/default behavior. It does not validate malformed
  Unicode, preserve graphemes or replace protocol byte-limit validation.

- MainActivity confirmations use UiConfirmationAuthority foreground/session
  tickets, independently of Fragment view tokens. Consume once before the
  action, revoke before dismissal, and deny registration while framework
  cleanup reenters. Service changes retire consent; click-time action
  admission still needs a fresh snapshot. Keep permission/autostart policy
  separate and use harmless callbacks in Activity lifecycle regressions.

- Give the content surface one opaque owner: the theme window resolves
  colorSurface while phone/tablet activity roots remain transparent. Check
  both night modes and both width qualifiers; the Android 12 splash keeps
  its separate brand background. Do not silence Overdraw or change vector
  geometry to erase unrelated Lint warnings.

- vcpkg's emulator triplet is x64-android; Android and emulator ABI names
  remain x86_64. Keep triplet, installed prefixes and cache inputs aligned.
  Both Android overlay triplets include their pinned upstream first and set
  API 29 afterward; an outer cache variable cannot override upstream API 28.
  Workflow-negative fixtures must copy contrib/ci/android with the actions.

- Document factory validation separately from direct record construction.
  TorrentRow.from bounds decoded fields; its canonical constructor does not
  impose those checks. Settings generation fencing suppresses obsolete UI
  completion but does not cancel an admitted configuration write. UiText's
  closed vocabulary localizes known diagnostics and preserves unknown text;
  this presentation layer is not a secret-redaction boundary.

- UiText is a closed presentation vocabulary for snapshot status and safe
  error categories. DTO/wire tokens and unknown text stay unchanged. Supply
  localized labels and active-locale percentages to TorrentRow, including
  TalkBack; UTF-16 caps must not split surrogate pairs.
- Language preference presentation canonicalizes regional/script variants;
  unknown scripts use English while empty AppCompat locales mean System.
  Explicit Hans takes priority over region; Hant never becomes Simplified.
- Services and Quick Settings do not inherit Activity locale contexts on
  API 29-32. Use ContextCompat.getContextForLanguage with the pinned AndroidX
  core, and refresh notification text/channel names when locale identity
  changes even if daemon state did not. Device refresh remains CI-only.
- Plural instrumentation compares unformatted resource templates when
  checking categories; formatted counts would differ even if the category
  were wrong. Cover Russian 11/21/22 and Chinese's single other category.

- The wide activity uses a weighted outer content area and native relative
  positioning for its rail, divider and remaining fragment width. Do not
  nest a second weighted layout there or add a dependency just for bounds.
  Preserve logical start/end placement and the rail/fragment IDs. Root
  colorSurface and the theme's brand_background are different roles in
  both palettes: removing the former to silence Overdraw changes colors
  unless window paint authority is updated deliberately at the same time.

- Compound vector drawables on the log empty-state view use an explicit
  AppCompatTextView with `app:drawableTopCompat` and `app:drawableTint`.
  Keep its ID, accessibility live region and text styling unchanged when
  adapting drawable attributes; a plain platform TextView does not consume
  AppCompat attributes. Review other layouts for the same attribute pair
  rather than suppressing UseCompatTextViewDrawableXml. Lint success and a
  built APK do not replace the optional API-29 view-inflation checks.

- The AGP native wrapper is a separate top-level CMake entry point. Keep a
  literal `project(OpenI2PdAndroid LANGUAGES C CXX)` after its minimum-version
  declaration, even though the shared build subdirectory declares its own
  versioned project. Otherwise CMake inserts an implicit project before the
  wrapper policy baseline. Dependency prefixes passed by CI should use the
  active package-config discovery interface; remove unused legacy FindBoost
  include/library hints at their invocation sites, not by reading them only
  to suppress warnings. Review both arm64 and optional emulator prefixes.

- JNI static methods receive a mandatory `jclass` argument even when their
  bodies do not use it. Omit unused names in native definitions instead of
  disabling parameter warnings; preserve types, position and exported names.
  Review adjacent entry points globally, since an early core compile failure
  can hide JNI warnings seen by an earlier revision. If an unused documented
  name is removed, describe the VM argument in prose rather than retaining an
  unmatched Doxygen `@param`. Class references passed as actual operation
  operands, such as the SAF bridge type, still require named ownership.

- Dialog callbacks capture `UiDialogEpoch.Token` when the form is created,
  not when clicked. Recheck current view and mutation admission before work;
  retire authority before framework dismissal. Nested torrent forms require
  bounded registrations rather than replacing their parent, and capture the
  selected session so an old form cannot target a newly selected tunnel.
  Preserve custom OnShow button validation and SAF picker ownership when
  changing dialog construction. JVM authority and device lifecycle tests
  cover different seams; neither substitutes for the other.
  Register torrent dialogs immediately before showing, after content
  validation, so malformed pages do not consume retained registrations.
  Activity-owned confirmation/permission flows remain a separate lifecycle
  boundary; do not apply Fragment teardown mechanically to MainActivity.
- API-29 instrumentation fixtures obey the runtime floor too. A class-only
  `String.method` source pattern misses instance calls such as literal or
  variable `.repeat(...)`; the guard now checks their member-call shape and
  preserves unqualified local fixture helpers. Ambiguous names such as
  `lines`/`transform` require receiver-aware Lint instead of a blanket ban.
- SAF creation charges retained provider IDs/URI strings and relative paths
  through `TorrentSafCreationBudget` before collection insertion. Measure
  UTF-8 bytes, reject malformed surrogates, and keep the native 255-byte name
  rule. Check full and final partial-piece hashes before appending. JNI's
  byte-array metadata entry independently limits aggregate paths before copy
  or filesystem-path construction; it does not use Modified UTF-8. These
  retention budgets exclude allocations internal to provider cursors and do
  not make a blocked provider cancellable. Keep JVM and JNI multibyte/bounds
  regressions with the implementation.
- Import, creation and export hold process-wide `TorrentSafGrantLeases`
  tokens through provider IO, including borrowers needing no new mode. The
  registry aggregates acquired modes and defers mapping-detach/rollback
  revocation until the last borrower retires. All registry/framework work
  runs under mapping authority; retirement itself is atomic and nonblocking.
  Busy cleanup drains on the next authority entry. Preserve pre-existing
  modes on failed selection. JVM regressions cover overlap, cap, ownership,
  adoption and retirement; instrumentation covers authority contention.
  External-process consumers and providers ignoring cancellation remain
  outside this process-local guarantee. Failed framework cleanup retains the
  permission without an unbounded retry registry.
- Error messages published in `RouterSnapshot` are an information boundary.
  Map internal exceptions to a closed set of generic categories; never copy
  `Throwable.getMessage()`, causes, class names or stack traces into snapshots
  because provider data and local paths can appear in any of them. Keep a
  pure-JVM negative test with path/secret markers.
- A guard such as `#if !defined(ANDROID)` can compile out the only use of a
  shared parameter. Mark it `[[maybe_unused]]` with the platform reason
  (`DetectDataDir(..., [[maybe_unused]] bool isService)`) instead of
  changing the signature or adding a suppression flag (CW-010).

- The 2026-10-31 Lint report found 51 warnings across 17 issue IDs. Local
  resource/UI edits address 34 instances by static review; the remaining
  ChromeOS ABI, branded vector-path, nested-weight and background-overdraw
  findings need dependency or design review. The exact run and unresolved
  groups are tracked in `.agents/audits/ci/COMPILATION-WARNINGS.md`; none is validated
  until Android Lint runs on the corrected revision.
- Torrent SAF creation reports progress bytes separately from its terminal
  result. The terminal value carries encoded torrent metadata or a localized
  error; it does not grant authority over the stored payload. Keep comments
  aligned with that distinction when changing the ViewModel or broker.

- AGP may place ABI-split and universal APKs below variant-specific output
  directories, with names that vary across plugin versions. CI should inspect
  all discovered app APKs, exclude instrumentation APKs, select debug/release
  variants by exact split filename and confirm each library's ELF machine,
  JNI exports and app assets. Reject mixed ABI directories in the split
  checks and independently in both signer inspections. Export the exact
  arm64 debug APK path for the DEX scan. `GITHUB_ENV` values are
  available to later runner steps but not interpolated into an action's
  `with:` expression; stage APKs to a fixed workspace directory before
  uploading artifacts.

- ANDROID-019 uses ownerExecutor views over one process FIFO for all service
  worker submissions. Retire and append mandatory stop atomically; drain
  previously accepted work before stop and new-owner work. Reject stale submit
  and stale retirement. Never hold the epoch monitor during JNI or shut down
  the process FIFO from onDestroy. ServiceOwnerEpochTest is JVM seam coverage
  only; platform service recreation/JNI evidence remains pending.

- SAF import/create/export progress and completion use
  `TorrentSafCallbackPublisher`: capture `ownerEpoch` when accepting the
  request, queue onto the main handler, and re-check the epoch at delivery.
  This closes both already-queued and provider-posts-after-purge callbacks;
  provider cleanup may still finish after retirement. The callback runs under
  the epoch monitor, so keep it short and never wait for shutdown or JNI there.
  `TorrentSafCallbackPublisherTest` covers queued-before-retire,
  post-after-retire and current-owner delivery; Android CI remains pending.


- ANDROID-018 uses `daemon/DaemonInit.h` to unwind acquired logging/crypto/
  storage/context phases on failed init. Context persistence drains before
  storage revocation; stopped logging resets to stdout. Preserve durable keys
  and irreversible sandbox effects. `test-daemon-init-rollback` exercises the
  ledger only; production cleanup and JNI/device evidence remain pending.


- `DaemonLifecycle.h` owns the native start transition under `NativeCallGuard`.
  The inner `DaemonAndroidImpl::start()` must invoke `Daemon.start()` even
  while the owner has published `Starting`; treating that state as a duplicate
  skips the real start. `test-android-daemon-lifecycle` covers the portable
  owner contract; JNI linking and actual device restart remain pending CI.
  Failed start after successful init still invokes teardown to release
  crypto/logger initialization state; the common transport-failure cleanup
  alone is incomplete for retries. Phase-aware failed-init unwind is implemented separately in
  ANDROID-018; do not infer production cleanup from the helper's state reset.
- Pinned Material 1.14.0 `TextInputLayout` supports both `setHint(CharSequence)`
  and `setHint(@StringRes int)`. Check the pinned dependency source before
  classifying a resource-ID call as invalid; older API recollection is not
  evidence of a current source defect. Its input lives inside the internal
  `inputFrame`, so tests must find the ancestor layout rather than assuming a
  direct child. Material's `LoadingIndicator` references
  `androidx.graphics.shapes`; keep the explicit
  `androidx.graphics:graphics-shapes:1.1.0` runtime pin in
  `android/app/build.gradle` instead of relying on the older transitive.
  `IrcViews` layout resizing posts a relayout when attached and detached test
  measurement must call `requestLayout()` before each pass; restore a
  matching activity intent before `ActivityScenario.recreate()` after
  `onNewIntent()`. Pinned `MaterialButtonGroup` always owns a trailing
  `GONE` overflow-button child even with overflow disabled; new buttons
  insert before it, so tests must count the group's children including
  that overflow and assert label positions rather than assuming only the
  labels are present.
- `DocumentsProvider` overloads can make a fixture helper call ambiguous when
  a null argument matches both a platform `Bundle` and a helper `String`.
  Cast null to the intended overload type in instrumentation tests rather than
  changing the provider API or hiding the ambiguity through a test wrapper.
- AGP 9.4.1 does not expose `android.bootClasspath` on the application DSL.
  The manual `sourceJavadoc` task gets platform classes from
  `androidComponents.sdkComponents.bootClasspath`, kept as a task input
  provider alongside the debug Java classpath.
- `RouterCommand` is a sealed interface of nested records decoded by
  `fromAction`; `RouterService.onStartCommand` must keep an exhaustive switch
  with no `default`. Adding an action requires a record, mapping, service case
  and `RouterCommandTest` update.
- Every asynchronous lambda must capture an effectively-final owner/sink
  reference. If a local is normalised or reassigned before queuing work, copy
  the validated value into a final local before creating nested callbacks;
  use a distinct name for each nested generation token. The Android Java 25
  compile lane caught both patterns in the torrent SAF progress callback and
  address-book unblock callback.
- Address-book subscription add/remove, router ban/unban and live
  transit/bandwidth/share controls use dedicated bounded JNI calls through
  `RouterService`'s worker; keep them separate from the torrent command
  allowlist. Validate accepted values in Java and native code, reject a
  stopped router, and keep JNI off the main thread. Runtime controls enqueue
  typed daemon operations and do not update restart-required preferences.
  Fragment callbacks must be invalidated by the view generation and release
  the busy state when the view is destroyed. Subscription removal opens a
  confirmation first, then routes the positive action through
  `submitSubscription`; that submission-time gate is authoritative because
  another mutation can begin while the dialog is open. `RouterService` caps
  merged retained logs before publishing the snapshot list. The
  `control-security-static` contract pins these source boundaries; it is not
  a substitute for Android UI/runtime coverage.
- Router data storage is internal-first (`getFilesDir()/open-i2pd`); fresh
  installs never create external router data, and an existing legacy external
  directory is selected only after bounded owner/tree validation. Migration in
  `DaemonWrapper.DataDirPolicy` runs under the process monitor and
  cross-process `.open-i2pd-data-dir.lock` (O_NOFOLLOW/O_CLOEXEC regular
  owner-only lock file), rejects symlinks, foreign owners, nonregular entries,
  conflicting internal/external trees and unsafe stale staging, and enforces
  limits (100,000 entries, 256 MiB, depth 32, 32 MiB snapshot). It snapshots the
  validated tree with `openi2pd-legacy-snapshot-v1` and per-file SHA-256 in
  the `.open-i2pd-legacy-snapshot` sidecar, copies into `.open-i2pd-migrate-*`,
  verifies bytes, fsyncs every copied file
  and directory, atomically writes the snapshot, revalidates both trees, then
  atomically renames the staging directory and fsyncs its parent. On copy
  failure the untouched validated external tree stays selected rather than
  creating a second internal identity. External cleanup requires a verified
  snapshot match with synced roots and uses `.open-i2pd-cleanup` tombstone rename/delete
  with `migratedCleanupPending` reported until durable completion; the snapshot
  is removed only after cleanup is durable. `RouterConfigStore` uses the same
  lock, no-follow resolution and atomic private temp/write/rename with directory
  fsync. `DataDirStatus` and the sanitized path propagate through
  `RouterSnapshot`, `RouterControlCodec`, `RouterService` and `AboutFragment`
  (worker fallback under the same lock, reject invalid status tokens, never
  hard-code an external path). Regression: `RouterDataDirPolicyTest`; it is
  pure-JVM/static preparation, not device validation.
- Router listening-port settings display symbolic `auto` and store native `0`:
  normalize `auto` case-insensitively and strip leading zeros on save/display
  (`auto`/`AUTO`/`0000` store `0`, display `auto`; `04444` stores/displays
  `4444`; `65536` and non-digits are invalid). The bundled Android `i2pd.conf`
  comment documents `reseed.zipfile` as a local ZIP path only, not an HTTPS
  URL (`reseed.file` remains the HTTPS/SU3 option). Regression:
  `RouterConfigStoreTest` for the pure-JVM normalization; no Android device
  validation is claimed.
- `LogLevel`/`LogFilter` use minimum-severity views (`WARN` includes errors;
  `ALL`/`DEBUG` are unfiltered). Classify native tokens with `Locale.ROOT`.
  Keep native `none/critical/error/warn/info/debug` synchronized with
  `DaemonWrapper`.
- Service commands use `stopSelfResult(startId)` through
  `ensureForegroundOrFail`/`stopSelfIfIdle`; clear-logs bumps `logsEpoch` but
  keeps the sequence cursor. Do not close a SAF descriptor from the canceller.
- Restart admission uses `DeferredRestart` and the wrapper state monitor;
  a pending ticket waits for start cleanup without polling the control FIFO.
  Stop/replacement invalidates queued tickets, and the owner epoch gates the
  short admission transition atomically with retirement. Launch and callbacks
  run outside the wrapper monitor. Acquire the epoch authority before the
  wrapper monitor; never invoke the external gate while holding that monitor.
  Completion means thread launch was
  accepted, not native readiness; keep `restartInProgress` until that result.
  Explicit Stop invalidates the service restart generation before its native
  stop reaches the FIFO. A failed Thread construction/start must unwind
  `startThreadRunning` through the same completion path. The framework-free
  regression covers deferred admission, cancellation, replacement, retirement,
  rejection and failed launch; JNI/device restart execution remains pending.
- Persisted `RouterRunState` transitions are serialized by
  `RouterService.runStateLock`. Build read/modify/write transitions inside
  `updateRunState`; for a state computed before taking the lock, use
  `RouterRunState.saveIfNewer` so the generation comparison and preference
  write share that monitor. Equal generations must be rejected because two
  candidates derived from one snapshot can conflict. The JVM regression pins
  stale/equal rejection without changing persisted keys or format.
- UI locale catalogs are `values` (English source/fallback),
  `values-es`, `values-ru` and `values-zh-rCN`. Use the language tag `zh-CN`
  in `locales_config` and the resource qualifier `zh-rCN` in
  `localeFilters`. Every **translatable** key needs all
  four catalogs; `translatable="false"` identifiers (`app_name`,
  `services_bob/sam/i2cp`, `value_unknown`, `repository_url`, `license_url`)
  and the language/bandwidth/loglevel value arrays are deliberately exempt. Use `openi2pd-i18n` for new visible
  strings. Per-app selection uses `AppCompatDelegate`, never the device locale.
  Do not translate protocol/status tokens, config values or user data.
- Lint cleanup from run 41222227216 at SHA 45f5f739 was source-level
  evidence only. Keep the Application instance (not generic Context) as the static
  SAF registry owner, localize address-book row and accessibility formats,
  and use locale catalogs for count-bearing session labels. Since SAF byte
  progress is a `long`, keep its resource wording noun-before-number rather
  than narrowing it to Android plural APIs' `int` quantity. `values-v29` is
  redundant at minSdk 29; API-33 manifest attributes remain annotated, and
  only the API-33 launcher variant owns the monochrome layer. Keep the 48dp
  log empty-state glyph separate from the 24dp toolbar glyph. The compact
  bottom bar and wide navigation rail intentionally replace one another; keep
  the `InconsistentLayout` annotation scoped to those two views. Do not add an
  APK ABI unless the Gradle/vcpkg dependency prefix for that ABI is packaged.
  The brand vectors intentionally retain their path geometry; lint's vector
  complexity warning is not permission to redraw them. Recheck these decisions
  against the complete Lint report after manual CI runs.

- Java 25 source features are not Android library APIs. Virtual threads,
  scoped values and structured concurrency remain guarded; D8/R8, Lint,
  APK and device evidence are pending.

- Runtime administration has an Android bridge: `I2PD_JNI` exposes
  `getSubscriptions`/`addSubscription`/`removeSubscription`/`banRouter`/
  `unbanRouter`, `RuntimeAdminPolicy` validates the closed typed inputs and
  `RuntimeAdminFragment` plus `RuntimeAdminParityTest` exercise them. Router
  blocklist *counters* still have no Android surface; `torrentCommand` must
  never be widened to accept `ADMIN` verbs.

- Administrative JNI entry points stay a closed typed set and go through the
  daemon-owned queue: tunnel start/stop (name ≤64), reseed (non-blocking status
  token), add/replace address (name ≤255, destination ≤1024, `Exists` feedback),
  subscription add/remove (URL ≤512) and NetDb ban/unban (44-char hash). Bound
  every string with `GetStringLength()` before UTF-8 conversion, reject on a
  stopped router, and never expose private keys, credentials or paths.
- The router UI is native Material; there is no web console or INTERNET-facing
  administration surface.

- Android permissions are per UID: a second same-UID process is containment,
  not privilege separation; `isolatedProcess` loses INTERNET and persisted SAF
  grants. The SAF broker stays `:torrent_storage`. Review the UI boundary
  (`IRouterControl` and `IRouterObserver`) independently of SAF recovery.
  For new operations update RouterControlOp, RouterControlClient,
  RouterControlEndpoint and repository/service consumers together. Keep
  synchronous reads on the client FIFO. Bind every page to the caller
  UID/PID and generation, and never rely on a remote oneway PID. Watch
  callbacks must match the current subscription as well as the connection.
  Keep SAF metadata behind a session-scoped export ticket. When extending
  the address/network REVIEW vocabulary update RouterControlOp.review,
  JNI's closed dispatch and the positive and negative JVM fixtures.
  When extending RouterSnapshot update both directions of RouterControlCodec and the
  full-record JVM fixture. Device evidence must include a remote Binder
  and stale-session denial, not only a same-process interface test.
- `RouterService` owns the router, not an Activity. `RouterRunState` persists
  `run_phase`/`graceful_deadline_epoch_ms`/`run_generation` plus the legacy
  `should_run` mirror; an expired drain is terminal across START_STICKY/boot, a
  live drain re-arms only after `startedOkay`, and corrupt deadlines fail closed.
  `onTaskRemoved` keeps the daemon; `onDestroy` purges callbacks.
- A broadcast never persists a run. `BootUpReceiver` requires the persisted
  non-stopped intent for both actions (plus the boot-autostart marker for
  `BOOT_COMPLETED`) and then delivers `RouterService.requestRestore(context)`,
  which is an intent with **no action** so `onStartCommand` reconciles exactly
  like `START_STICKY`. Sending `ACTION_START` from a receiver re-persists
  `Running` before the service sees the state, which resurrects a stopped
  router and converts a finished drain into a fresh run. The decision is the
  pure `BootUpReceiver.mayResume(action, autostartEnabled, runIntentRequested)`
  seam; `BootResumePolicyTest` (JVM) pins the matrix and
  `RouterServiceLifecycleTest` adds a device-side negative broadcast case.
- SAF AIDL v5 retains the v4 payload/inbox/export surface and adds bounded
  creation-job methods; exact version mismatch fails closed on rebind.
  Preserve the selected tree as temporary read-only authority. Audit
  scan cancellation separately from revocation after a preview. Neither
  a stale session nor a new broker can resume an earlier token. Require
  the storage role for native metainfo preview and keep admission to
  `importTorrent` on the router side after complete chunk assembly.
  Exercise changed same-length documents and closures during a scan.
- Keep the SAF `handshake` generation and caller-bound `openControl`
  endpoint, one-shot owner-bound `prepareExport` →
  `openExport(token)`, `retire(generation)`, `(uid,pid)` ownership on every
  handle/root/operation/token, owner-scoped cancel/close/revoke, typed admission
  and a 15 s cancel / 30 s process fence. Admission caps are 8 concurrent
  operations, 4096 handles, 128 tree roots, 8 export tokens (30 s each), URI/
  path <=8192 chars, 32 path components and 16384-byte read/write chunks.
  Raising any cap is an AIDL contract change requiring coordinator review. No
  FD crosses Binder; never delete a user-chosen export document automatically.
  Check both future timeout and caller interruption paths for remote
  advisory cancellation. Restore the interrupt flag and keep provider
  deadlines and broker generation checks in effect.
- Native code claims one process role (`Router`/`StorageBroker`/`Su3Verifier`)
  before its first router/document/verifier entry; a conflict returns
  `process-role-conflict`. Every router-only JNI entry calls the single
  `AdmitProcessRole(..., Router)` gate before JNI conversion/state access,
  returning fixed false/nullptr/zero; the closed exemption allowlist is role
  claim/query, `getABICompiledWith`, SAF broker (`StorageBroker`) and isolated
  SU3 (`Su3Verifier`) calls that still require their exact role.
  `initializeSu3Verifier` claims `Su3Verifier` and installs the shared
  `InstallAndroidProcessSandbox()` (`PR_SET_NO_NEW_PRIVS` + TSYNC seccomp)
  before `InitCrypto(false)`, failing closed on either failure; the SAF broker
  uses the same helper. `stopDaemon` publishes the native stop token before
  the monitor and a start returns `start-canceled`; the JNI empty-string path
  must never pass a null `jchar*` and must clear exceptions/local refs on
  failure. Host tests pin the pure role matrix; Binder/seccomp/device behavior
  remains pending manual API-29 evidence.
- Separate Gradle/NDK compilation and host JVM results from device evidence.
  Successful arm64 linking does not exercise Binder/SAF permissions,
  provider cancellation or process separation on a device. Inspect whether
  optional API 29 instrumentation actually executed before claiming those
  boundaries validated.

- Android torrent commands go through `I2PD_JNI.torrentCommand`, whose allowlist
  must admit every verb the Java UI builds: single/bulk start, stop and
  reannounce, remove-all, recheck and the existing magnet/tracker/comment
  verbs. A UI action rejected by the allowlist is a defect, not a fallback.
- SAF creation tracker hints use the creation-scoped validator; they must not
  require an engine torrent id, and the admin tracker verb still requires a
  positive id. Use `TorrentControl.single` for start, stop and reannounce.
  Use `TorrentControl.ListOwner` for both removal forms. The embedded JNI
  endpoint requires the revision guard even for metadata-only requests.
- SAF metainfo creation is an AIDL v5 broker job in `:torrent_storage`
  (`beginCreation`/`creationStatus`/`readCreation`/`finishCreation`/
  `cancelCreation`): bound to broker generation, exact `(uid,pid)`, active
  control endpoint and a one-shot token; max 2 jobs, 8 MiB result in exact
  ordered 1..16384-byte chunks, 30-minute overall deadline, 30 s stall cancel
  and 60 s stall fence checked every 5 s, 120 s terminal tombstones. Provider
  enumeration/read/hash/encoding runs only in the broker creation executor
  under `ioLock` and a per-call gate rechecking job authority, grant, control
  endpoint and deadline; `RouterService` only holds the temporary grant lease
  and polls bounded status/chunks with owner-epoch fencing. Never replay an
  ambiguous begin/read/status/finish on rebind or death; cancel the original
  bound job. Creation fences only that job and never retires the broker or
  unrelated payload handles; a provider that never returns can still hold
  `ioLock` (device/provider validation pending). SAF creation uses the closed
  tiered v3 envelope `!openi2pd-saf-meta-v3:<commentHex>:<createdByHex>:<counts>:<seeds>`
  while legacy flat/v1/v2 keeps one tracker per tier; UI accepts flat lines or
  contiguous `tier:URL` rows and 16 KiB..64 MiB power-of-two pieces. JNI
  `buildTorrentMetadataTiered` admits only Router/StorageBroker and validates
  matching contiguous tier arrays; `buildTorrentMetadata` remains a legacy
  wrapper.

- Torrent comments page through `TORRENT-DETAIL <tunnel> <id> [offset]
  [limit]` via `TorrentControl.commentPage`; offset 0/limit 16 keeps the
  historic line. Read `comments.offset/count/total/visible/hidden/local/
  truncated`, show age/local markers and hidden previews, and report a busy
  refusal instead of silently dropping an action. The four comment strings
  ship in en/es/ru/zh-Hans; keep placeholder parity.

- SAF payload startup probes each document via `TorrentFile::ProbePayload`
  (open exact final name, `create=false`, close). Missing/deleted/revoked
  documents stay missing and their pieces remain downloadable; zero-length
  documents are never opened. Do not mark every SAF file present or trust the
  resume bitfield for provider storage; present documents are still hashed.
- The broker watchdog starts only after `ioLock`; a queued operation must not
  be cancelled/fenced for a stalled sibling. Bind retries are 6 with 250 ms→10 s
  backoff; success clears exhaustion but restores attempts only after a 30 s
  stable binding; `initialize`/selection/status may re-arm once per window.
  No-seek/socket providers and short writes fail closed without staging.
- Instrumentation fixtures: nested multi-file tree, zero-length, deleted,
  revoked, same-length-replaced, no-seek/socket, read-only write failure and
  post-retire rebind. Device runs are the evidence.

- Java 25 is the real source/class-file target; never lower it. Records,
  sealed types and type-pattern switches require D8 to remove
  `java.lang.Record`/`ObjectMethods` and lower `SwitchBootstraps.typeSwitch`
  and `MatchException` at minSdk 29. A javac success is not ART evidence.
- The compile classpath resolves JDK 25 APIs: keep API-30+/33+
  collection/String/stream APIs and all virtual-thread/scoped-value/FFM/KDF
  APIs out of `src/main` and `androidTest`; `src/test` runs on the build JDK.
  Keep Kotlin compilation disabled through the app Android DSL. Check
  `CommonExtension.enableKotlin` in the pinned AGP API on upgrades.
- Every Java native declaration needs a header and `Java_*` definition;
  run `android/tools/check-android-jni-symbols.pl`. `noexcept` must match,
  `GetStringChars` needs an RAII owner, pending exceptions must be cleared, and
  no Activity/Listener may be retained. Reuse the process-lifetime SAF bridge
  global class reference and keep old bridges alive for their payloads.
- Prepared gates: all nested probe classes dexed at `--min-api 29`, DEX 039
  and no record/type-switch bootstraps in every packaged DEX; the checked-in
  Java 25 config guard (`check-config.sh`) enforces the API-29 source
  denylist, reflection/method-reference forms and JDK-only families. Real
  Gradle/D8/R8/Lint/device evidence is manual CI only.
- The CI Java 25 D8/R8 probe must follow `:i2pd:assembleDebug`: unit-test and
  lint tasks alone do not establish app dexing. Resolve the tool's container
  through the actual plugin classloader rather than assuming a Maven module
  or cache layout; do not substitute a separately pinned historical R8.

- Native GUI contract: `UiFactory` owns the programmatic-screen row and
  column helpers (48dp target, logical padding, centred `MaxWidthLinearLayout`,
  content/state description). Never build a screen-local button or a hard-coded
  dp inset in a fragment. Programmatic screens must keep the `w600dp`
  `content_max_width` cap; secondary destinations stay hidden while a detail is
  open and every fragment tag must be hidden on destination change.
- SAF grant mutation is service-owned: `RouterService.selectPayloadTree` /
  `detachPayload` / `readTorrentStorageStatus` run on `safWorker` and report a
  typed result on the main thread. Never call
  `TorrentSafStorage.select/detach/status` from a picker, row or request
  callback: they commit the grant map, query live URI permissions and may
  re-arm a bounded broker bind, so the UI must neither block on them nor drive
  the bind sequencing itself.
- Replacing a persisted SAF tree releases both modes of the old,
  unreferenced tree after the mapping commit; never reuse the new tree's
  acquisition flags, since a read-only replacement can otherwise leave stale
  write authority. `releaseUnreferencedGrant` is shared by replace/detach and
  uses the same dedicated `MappingAuthority` as take/commit and failed-commit
  rollback. Obtain the preference snapshot within that authority and keep
  reference check plus framework release in one operation. Concurrent or
  reentrant mutations return false without waiting; cache invalidation and
  broker binding run after authority is released, never beneath its mutex.
  This serializes only in-process writers: a future multiprocess preference
  writer requires a single authoritative IPC owner. Framework release failure
  is best effort; instrumentation prepares mode/reference/failure, contention
  and reentrancy regressions.
- `TorrentDocumentReader` observes both thread interruption and the caller's
  cancellation supplier before and after every read, including EOF. Import
  passes its `CancellationSignal`; the reader never clears interrupts or
  closes caller-owned streams. These checks prevent another read or acceptance
  after observed cancellation; they cannot interrupt a provider already
  blocked in read. Pure-JVM regressions cover those boundary cases.
- The service SAF lane is created by `TorrentSafTaskExecutor`: one active
  operation and sixteen queued requests, with `AbortPolicy`. A blocked
  provider must never cause unbounded callback/grant retention or execute
  provider work on the UI thread. Preserve typed rejection completions and
  owner-epoch delivery fencing. `shutdownNow` discards pending tasks and
  requests interruption; it does not prove that a provider has stopped.
  The framework-free JVM regression pins saturation, recovery and retirement.
  Other executors need their own admission design: the service-owner FIFO
  must retain its mandatory final stop, and broker cleanup cannot simply
  reject descriptor closure when a generic bounded queue fills.
- SAF grant and status completions use `TorrentSafCallbackPublisher` with
  the accepting `ownerEpoch`, including invalid-input and executor-rejection
  paths. Checking `destroyed` before `Handler.post` leaves a retirement race;
  check the epoch when the queued callback actually runs. A busy SAF queue
  completes with false (grant) or an empty diagnostic (status) for a current
  owner. Retirement drops delivery. TREE takes `torrentInFlight` for the
  lookup and persistence transaction. Read-only status and explicit detach
  must never clear another operation's slot.
  `TorrentSafCallbackPublisherTest` covers queued and post-retirement
  delivery suppression independently of Android framework scheduling.
- I2PSnark snapshots are decoded by the bounded `TorrentRow` record, not by
  direct map lookups in the fragment. A non-numeric id is rejected, a bad
  hash/magnet is dropped and counters/percent are clamped; `TorrentRowTest`
  pins it on the JVM.
- Notification: one drain action only, chosen from the lifecycle state
  (Graceful stop vs Cancel graceful stop) with `setOnlyAlertOnce`; the
  graceful countdown is not a live region.
- `android_ui` is an opt-in dispatch input for the API 29 x86_64 emulator lane.
  It is prepared, not executed; do not claim device/TalkBack/visual evidence.

- Counts use `<plurals>` in all four locales (ru one/few/many/other) and
  `getQuantityString`; never concatenate a number with an English plural.
  The locale guard models Android quantity categories per locale. English uses
  one/other and Spanish uses one/many/other.
  Russian uses one/few/many/other, and Simplified
  Chinese uses other only. Do not restore Chinese `one` entries to appease a
  checker; Android Lint treats them as unused.
  Placeholders are positional (`%1$s`). User-visible validation errors use
  resource ids (`TorrentControl.UserMessageException`), and the log row,
  notification channel and torrent labels are resources. `zh-TW`/`zh-Hant`
  must fall back to English; `LocaleResourceTest` pins both rules.

- Use Javadoc for lifecycle-owning services, Binder/AIDL contracts, SAF
  authority and JNI reference/exception rules; state main-thread versus
  executor responsibilities. Follow
  [`docs/source-documentation.md`](../../../docs/source-documentation.md);
  doclint runs with warnings as errors in the manual lane.


- `ANDROID-036` records address-book generation/single-flight and null
  progress-consumer assumptions resolved statically in the current tree.
  New UI callbacks must capture the view generation and check the busy gate.
  The blocked-list read, metadata-export picker, SAF creation-source pickers,
  `removeSubscription` single-flight and the shared blocked-list busy gate are
  implemented/static and await Android runtime/Java 25 CI; `TorrentSafCreator`
  tolerates a null progress consumer. Setup autostart reads run off the UI
  thread with generation fencing.


- `ReseedPhaseToken()` and similar helpers return `std::string_view`;
  copy-initializing `std::string` from it is ill-formed because the string
  constructor is explicit. Use direct initialization, as in
  `i2pd_android.cpp` (CE-011).

- The Java 25 API-29 denylist must cover inherited `SequencedCollection`
  methods on `List` (`getFirst/getLast/addFirst/addLast/removeFirst/
  removeLast/reversed`), `String.stripIndent`, `Math.clamp` and
  `Thread.threadId`, not only class names and static factories. Keep the
  call-shape positive/negative self-test in `java25-probe/check-config.sh`.
- Metric label `TextView`s associate their value with
  `android:labelFor="@id/<value>"`; the layout checker requires the label
  immediately before the value and a resolvable id, and `UiContractTest`
  traverses the hierarchy to require exactly one nonempty label per value.
  `getLabelFor()` belongs to the label and returns the value ID; querying
  the value for a label ID reverses the contract. Labels need no view ID.
- A second same-UID process is not a privilege boundary; keep SAF authority
  and router/presentation split claims separate from Android UID isolation.

- Current Android source namespace is `dev.uhden.i2pd.router` and the
  installation ID is `dev.uhden.i2pd`; historical `org.openi2pd.router`
  rows are superseded. Keep exported Intent action strings and extra
  names stable. Android 51176338356 on 4984bc2bf validated build, JVM
  tests, Lint, locale fixtures and API 29 UI; upgrade and signing paths
  remain separate evidence.

- External VIEW torrent documents use a transient (non-persistable) SAF grant
  lease: `acquireTransientGrant` never calls `takePersistableUriPermission`,
  validates URI authority and is released exactly once. Radio/dialog and
  setup wizard callbacks capture owner/state, validate generation after
  rotation, save pending configuration, and use `OwnedDialogBuilder` for
  `onDismiss`; unit tests import `assertFalse` explicitly. Static contracts in
  `tests/check-control-security.cmake` expect three lease acquisitions and
  three releases across import/create/export.

- 2026-12-24 audit fixes: the UI process never reads `router_state`; the
  `SETUP` control operation returns the router-process setup decision while
  `router_presentation` stays UI-local. SAF `openControl` refuses cross-PID
  same-UID replacement, `openExport` inspects/prunes before consuming, and a
  failed provider document-ID query fails closed. Gradle permits only
  `arm64-v8a`/`x86_64` (offsets 3/4, universal 5), and the wide-layout
  divider carries the narrow `InconsistentLayout` ignore. Android CI verifies
  DEX/minSdk 29 on universal/instrumentation APKs and fails on unexpected
  Lint IDs; device UI/signing lanes remain separate pending evidence.
- Minimal magnet sharing accepts only the daemon's public magnet shape:
  lower-case 40-hex v1 hash, optional `dn` matching safe characters, and
  optional `xl` that must match the row total; no tracker hints, and preview
  checking must not append a second `xl` when the snapshot already has it.
- Android private-root creation now uses `TorrentControl.createV3` (V1/V2 helpers stay compatible): the source
  is one safe basename under the private root (no separators/`..`, printable
  ASCII), piece size is automatic (`0`) or a power of two from 16 KiB to
  64 MiB, privacy is public/private, and trackers are either flat newline
  lines (one tier 0) or explicit contiguous `tier:URL` rows starting at 0
  without mixing, empty lines or gaps; cap 100 records and 2048 characters
  per token, keep the request line within 4096 bytes, require at least one
  tracker for private torrents, and reuse the I2P-only creation tracker
  validator (HTTP/UDP destinations, no credentials). Recheck the catalog
  selection against the current session revision before submission.
  `TorrentControl.Creation` bounds/clamps progress fields and maps the
  cancelled markers; strings for piece size, trackers, progress, success and
  cancellation ship in all four Android catalogs. Provide a separate engine
  cancel action (`TorrentControl.cancelCreate` -> `TORRENT-CREATE-CANCEL
  <tunnel>`) distinct from SAF creation cancel
  (`RouterService`/`TorrentSafStorage.cancelCreation`); never route one
  through the other. These verbs are already in the closed JNI command
  allowlist, so do not widen it; keep native typo/allowlist checks unchanged.

- Runtime administration uses the existing closed `TUNNEL_ADMIN` JNI
  vocabulary for built-in protocol services and Sybil, not new generic
  verbs. `runtime-services` returns bounded `id|running|configured`
  rows; `service-set` accepts exactly `<sam|bob|i2cp|i2pcontrol>
  <on|off>` and returns `started|stopped|already-running|already-stopped|
  failed`; `sybil` accepts a canonical decimal limit 1..200 and returns
  bounded `sybil.*` key=value rows with plain sanitized entries; `sybil-run`
  accepts only `0` or `all`. Never return exception text or log service
  identifiers/secrets from this bridge. `RuntimeAdminPolicy.parseSybil`
  caps rows at 8, reasons at 16/160 characters and display-sanitizes them.
- Torrent creation metadata is optional strict UTF-8 with only tab/LF
  controls (1024/255 bytes). Private-root creation sends `TORRENT-CREATE-V3`
  with optional BEP 19 web seeds (`0..32` distinct public I2P HTTP URLs of
  1..2048 bytes, raw `url-list` <=16 KiB, disabled/cleared and rejected for
  private torrents); V1/V2 remain accepted. SAF creation uses the closed v3
  `CREATE` tier envelope
  `!openi2pd-saf-meta-v3:<commentHex>:<createdByHex>:<tierCounts>:<seeds>`
  with explicit contiguous tracker tiers, while legacy flat/v1/v2 arguments
  remain one tracker per tier and cap the first argument at 8192 characters.
  `buildTorrentMetadataTiered` appends trailing `byte[][] webSeeds` /
  `int[] trackerTiers` across Java, checked-in header and C++, validates
  bounds and role (Router/StorageBroker only), and is called by the broker
  creation job; `buildTorrentMetadata` stays a legacy flat wrapper. Validate
  before provider work and again in JNI, keep errors generic without echoing
  URLs, and ship the new strings in all four catalogs. Keep V1 compatibility,
  32-tracker and 4096-line bounds and resource-based field errors.
- Address-book conflicts use the existing unprefixed `REVIEW` path, not a
  new Binder opcode: `ADDRESS-CONFLICTS [1..200]` returns bounded
  `revision`, `conflict.count`, `conflict.truncated` and 5-field rows;
  `ADMIN ADDRESS-CONFLICT-ADOPT|KEEP <nonzero-revision> <name.i2p> <b32>`
  is gated by `RouterControlOp.review` plus prefix-offset revision checks
  (29/28), `RuntimeAdminPolicy.addressConflicts` all-or-nothing parsing,
  `conflictCommand`/`validAddressConflictCommand`, and JNI's
  `AddressConflicts`/nonzero `AdminAddressConflict` admission. The UI
  validates the full snapshot before offering an action, binds confirmation
  to captured revision/name/offered label, refreshes on `result=ok`, reports
  queued on `result=accepted`, never replays rejected commands, and keeps
  all 16 strings in four catalogs.
- Public server address dialogs show the QR and selectable full address
  plus on-demand visual identity aids through the existing worker-backed
  `REVIEW` path: `IDENTITY-ICON service <ticket>` (native-derived 3x3
  Identicon descriptor geometry drawn by `IdenticonView` with Canvas/Path,
  never SVG/WebView) and `IDENTITY-ART service <ticket>` (fixed 11x19
  printable ASCII RandomArt in a monospace non-wrapping TextView).
  `RouterControlOp.review` admits exactly `IDENTITY-(ART|ICON) router` or
  `service <32 lowercase hex ticket>` and JNI admits `IdentityArt`/
  `IdentityIcon` as non-transfer commands. `RuntimeAdminPolicy.identityArt`
  and `identityIcon` parse all-or-nothing immutable records; both callbacks
  check dialog token and view generation, show localized unavailable text
  per section, and keep the trust note that visual patterns are aids, not
  proof. The eight `identity_*` strings ship in all four catalogs; never
  log identity operands or parse HTML/SVG. Tests: `RuntimeAdminPolicyTest`,
  `RouterControlOpTest`, `RouterControlCodecTest`,
  `RuntimeAdminParityTest` and native `test-tui-protocol`; device/layout
  and JNI validation remain pending manual CI.

## Do not

- Do not compile, run Gradle, unit/instrumentation tests, Lint, an emulator,
  a device, project scripts, validators or compiler `-fsyntax-only` locally.
  Prepare checks for manual-only CI and use only static source inspection and
  read-only Git locally.
- About security status is read-only and validates both cloud/device
  extraction sections, base cleartext denial and rejection of any
  `cleartextTrafficPermitted="true"`, and exported components' strong
  protection levels (`signature`/`signatureOrSystem`); `privileged` is
  only a flag and never upgrades a normal/dangerous base level; absent
  optional components are not treated as exported. It reports manifest and
  platform-policy declarations, not native seccomp/no-new-privs or isolated
  service startup. Keep `RouterComponentAuthorityTest` device case and
  `check-junit-reports.sh` fixture in sync when adding tests.
- Do not bundle a JDK, add Kotlin/Compose, enable cleartext, export the service
  or reintroduce broad storage permissions.
- Do not add main-thread JNI, unbounded snapshots, raw native pointers, raw
  file paths, URI-to-path conversion or recursive SAF deletion.
- Do not weaken the SAF/AIDL authority checks or Binder recovery fencing.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

- JVM tests under `android/app/src/test/` for parsers/state/config; register
  in the Gradle test task.
- Instrumentation under `android/app/src/androidTest/` for navigation,
  lifecycle, SAF provider/cancellation, en/es/ru/zh-CN resources and JNI
  consistency; device execution stays a separate lane.
- The JNI checker compares Java, checked-in declarations and C++ definitions
  on receiver type, ordered parameters and return type. CI also compares
  the debug JavaCompile JNI header. Keep Java types with erased JNI C
  representation under explicit review and treat CheckJNI on the device as a
  separate check of executed paths.
- The API 29 UI contract measures compact dashboard touch targets at 200%
  font scale and checks wide navigation geometry in both layout directions.
  Keep physical TalkBack and rotation coverage separately tracked.
- Android CI: `android/tools/java25-probe/check-config.sh`,
  `verify-java25.sh` (class-file 69, D8/R8 `--min-api 29`, DEX 039),
  `check-android-jni-symbols.pl` and `check-android-locales.pl`;
  `:i2pd:testDebugUnitTest`, `lintDebug`, `lintRelease`, both 64-bit JNI links,
  packaged-DEX bootstrap scan and debug and release split checks. The
  opt-in `android-ui` job builds x86_64 API 29 and runs
  `connectedDebugAndroidTest`; it remains Prepared / not executed.
- Keep dependency coordinates pinned; no runtime download and no bundled JDK.
- Record APK/Lint/JNI/device results as pending until the Android job or a
  device run actually passes.

- `RouterStatusParser` must default a missing `statusCode` to `-1`; `0` is a
  valid online code and would make `hasStatus()`/live metrics lie. A missing
  internal files directory is an explicit `IllegalStateException`, not a
  nullable torrent path. The reseed status field sanitizes `|`, CR/LF and
  controls before the seven-field Java parser sees it.
- `content_max_width` needs a `values-w600dp` override as well as
  `values-sw600dp`; the rail layout uses `w600dp` and multi-window can select
  it without `smallestWidth >= 600dp`.
- Tunnel service names are bounded opaque protocol tokens. A slash does not
  make a name a filesystem path; Java tests must match the native length and
  control-character predicate rather than rejecting path-like spelling.
- JNI string conversion writes into owned storage only after construction.
  Review member declaration order for initializer calls that mutate sibling
  members. Device coverage must exercise valid short strings and a conversion
  that requires heap storage, plus over-limit and malformed UTF-16 controls,
  before inferring conversion correctness from a stopped-router result.
- For a protected boot broadcast, invoke the receiver callback with an
  intercepted service start and a positive restore control. This verifies
  receiver policy on device without claiming Android framework delivery.
- Payload-storage diagnostics cross Binder as closed tokens from
  `TorrentSafStorage` (`unavailable`, `private`, `revoked`, `read-only`,
  `cancelling`, `broker-unavailable`, `reconnecting`, `connected`), never as
  English provider text. Map them to localized resources at the fragment
  boundary; unknown/empty tokens render `value_unknown`. Add new tokens to
  all four catalogs and cover them in `TorrentSafStorageTest` and
  `LocaleResourceTest`.
- Clock diagnostics arrive as five appended fixed metric rows after the
  24 legacy rows (`RouterSnapshot.METRIC_ROWS` is 29). Pad 23/24-row legacy
  snapshots to 29 with `-`, treat invalid rows as unknown rather than
  synchronized, and keep offsets/ages within their bounds. No clock field
  grants routing or trust authority.

## Tracking

Use `ANDROID`/H, `PARITY-006`, `PRIVSEP-012` and SAF/state IDs. Record the
toolchain, minSdk, Java/native/JNI changes, tests and exact Gradle/device lane.
Update the Android design/Java 25 documents when behavior changes. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [Android service, JNI and SAF checklist](references/android-boundaries.md)
- [Android modernization](../../../docs/android-modernization.md)
- [Java 25 on Android](../../../docs/android-java25.md)
- [Global policy](../../../AGENTS.md)

For Android releases, verify the application ID independently of the Java
namespace and JNI symbols. Keep Gradle unsigned and pass its exact artifact
ID to the approved release signer. Verify the certificate, version metadata,
and native libraries before exposing the release artifact. The source
checker runs on OpenBSD and Linux: keep its grep -E denylist expressions
POSIX-portable (for example, delimit method references with
`([^A-Za-z0-9_]|$)` instead of GNU `\b`, which OpenBSD grep treats
differently). With release
splits and `universalApk = true`, assert the universal APK's
versionName/versionCode (base plus the highest ABI offset plus one) and its
exact unsigned artifact filename alongside the per-ABI checks; the signer
continues to publish only the explicitly verified arm64-v8a artifact.

For the startup policy, preserve the revision through review and
compare both values and the incremented pending revision on readback.
A queued admin result alone cannot confirm a durable replacement.
Keep line speed inputs distinct from existing transport ceilings.

Android address replacement first requests an add without overwrite.
After an existing-name reply, fetch and display the current name and
public label and submit the revision with ADDRESS-CAS. The JNI review
allowlist must refuse unversioned replacement.

For data-directory diagnostics and migration, keep status resolution off
the main thread, keep the legacy external fallback visible with its security
note, and never claim device migration or storage durability from the pure-JVM
`RouterDataDirPolicyTest` alone.

For listening-port settings, keep `auto` as a display alias for stored native
`0` and normalize case-insensitive/leading-zero input on save and display;
never write symbolic `auto` to `i2pd.conf`. Keep the bundled Android
`i2pd.conf` `reseed.zipfile` comment limited to local ZIP paths (no HTTPS
URL). Pure-JVM `RouterConfigStoreTest` does not establish device behavior.

For deferred restarts, track the request across worker admission,
native launch and the terminal DaemonWrapper state. Publish the
readiness waiter before sampling that state. Check duplicate intents
and cancellation before admitting the next owner.

Keep the torrent startup and limits dialog revisions separate. Bind a
nested startup dialog to a fresh owner while retaining the approved
session snapshot. Check the persisted/error flags after queued writes.

- Locate policy reload dispatch by the complete tunnelAdmin JNI
  signature. The identical running-state guard on getReseedStatus
  belongs to a read-only entry with no action or revision operands.
  Check all three reload verbs inside the owning method body.


When adding a status metric, count four queue rows before metric zero.
Keep the Binder row count, label indices and final codec fixture row aligned.

Private dialogs must set FLAG_SECURE before show, including on API
29. Gate the additional per-view content capture call and constant at
API 30. Keep autofill and IME restrictions independent of that guard.

For dashboard liveness, trace progress.sequence through metric row 23,
the bounded Binder codec and SamplerWatch. Preserve the 23-row reader
migration. A UI delivery gap restarts observation, and an unchanged
receipt says nothing about a specific executor until sampling resumes.

Gradle and instrumentation emit one `TEST-<class>.xml` per test class.
`android/tools/check-junit-reports.sh` must accumulate each required
suite across reports before requiring unit or device coverage; never
require two classes in one XPath report predicate. Keep the workflow
split-report fixtures synchronized. Sanitizer expectations must account
for retained ordinary characters as well as replaced controls and lone
surrogates.

Keep app-private controls such as the autostart marker independent of the
asynchronous RouterConfigStore load: exclude them from the configuration
row lock, bind their listener before loading, read the marker on the
`CONFIG_IO` executor rather than the UI thread, and use a separate callback
generation so a failed configuration load or a pending marker read cannot
overwrite a newer toggle. SAF inbox approval consumes the broker preview
before the native import; a failed read or refused import requires a fresh
review rather than an unconfirmed local retry.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: android modernization.

Documents project documentation.

-->

# Android modernization (Java 25 and Material 3)

Source baseline: PurpleI2P/i2pd-android commit
`f8633c6edc0246db310f98df3a178d19dff40810` (2.61.0), imported under
`android/`. No Android code is fetched at build time and no submodule is used.

Status: **source-level implementation complete for the current scope.** The
latest completed default Android run `51612689906` on `79cf34a95` passed
arm64-v8a/x86_64 debug and unsigned-release builds, 294 JVM tests in 37 suites,
Lint, Javadoc/JNI and DEX/JNI verification; API 29 UI and signing were
optional/skipped there. The last executed API 29 UI and production-signing
evidence remains the 4.1.0 run `51190994599` on `ebc9f39c1`. Physical-device/
provider checks and the December 2026 worktree fixes remain pending manual CI
and device validation.

## Toolchain

| Component | Selected | Notes |
|---|---|---|
| Gradle JVM / compiler | **OpenJDK 25** | Gradle JVM >=25; Java toolchain exact 25 |
| Java source/target | **25 / 25** | class-file major 69; not a JDK in the APK |
| Gradle | 9.9.4 | checksum pinned |
| Android Gradle Plugin | 9.4.1 | compileSdk 37 |
| compileSdk / targetSdk | 37 | |
| minSdk | 29 | Android 10 minimum; pre-29 compatibility paths removed |
| NDK | 30.0.16248370 (overridable) | r30 LTS; C++23 JNI build |
| Runtime | ART | executes DEX; no OpenJDK/V8 in APK |

See `docs/android-java25.md` for the `javac`/D8/R8 probe, class-file/DEX
evidence, AGP/Kotlin target limitation and Java 25 APIs unavailable on Android.

The app targets API 37 and enables UPnP by default. The Android JNI graph
links MiniUPnPc, and the manifest declares `CHANGE_WIFI_MULTICAST_STATE` and
the Android 17 runtime permission `ACCESS_LOCAL_NETWORK`. The app requests the
latter on first launch and holds a Wi-Fi multicast lock while the router runs
so SSDP discovery can reach the gateway. User denial leaves the router usable
but disables UPnP port mapping. Android 17 edge-to-edge, local-network and
foreground-service behavior still requires the manual device/Play review listed
below. No target-37 compatibility claim is made from static files alone.

## Modern Java/OOP usage

Java 25 is a source/class-file level, not a claim that every JDK 25 library API
exists on Android API 29. The application deliberately uses records for
immutable snapshots and typed results, sealed interfaces with exhaustive
pattern switches for service commands, switch expressions, lambdas/method
references, generics and `Optional` where they clarify a boundary. Streams and
collectors are not currently used in app source; prefer a clear loop or a
record-producing helper over a pipeline that hides a bound. `RouterCommand`,
`ReseedStatus` and `LogLevel` are the current examples; the service
still performs the same foreground checks, worker ordering and native calls.

Virtual threads, scoped values and structured concurrency are not adopted
because they are guarded library APIs on the supported Android levels and core
library desugaring is disabled. Material 3/Views remain the UI stack; no
Kotlin/Compose migration is implied. Published 4.0.0 candidate evidence is
recorded in [4.0.0 readiness](release/4.0.0-readiness.md); later changes and
physical-device evidence remain pending manual CI.

## Presentation architecture

```
MainActivity (AppCompatActivity)
  ├── DashboardFragment
  ├── NetworkFragment
  ├── TunnelsFragment
  ├── StatisticsFragment
  ├── SettingsFragment (PreferenceFragmentCompat)
  ├── LogsFragment (RecyclerView)
  └── AboutFragment
        │ observe LiveData only
RouterViewModel / RouterRepository
        │ private IRouterControl AIDL, no JNI
RouterService (started + bound, non-exported, :router process)
        │ owns DaemonWrapper and foreground notification
        ├── DaemonWrapper ──> I2PD_JNI ──> in-tree libi2pd
        └── app-specific files directory
```

- Activities/Fragments do not own the daemon, JNI or sockets. Configuration
  and autostart-marker access is bounded and runs on the settings worker, not
  the UI thread; only preference widgets are touched on the main thread.
- `RouterService` polls the bounded JNI status/log snapshot on a single worker
  executor and publishes immutable `RouterSnapshot`/`LogEntry` values on the
  main thread. The service owns the graceful-stop deadline on its main handler
  and enqueues the actual stop on that worker; `DaemonWrapper` publishes an
  explicit `stopping` state before entering native teardown. No Java timer
  thread calls JNI.
- `RouterRepository` exposes `LiveData`; `RouterViewModel` survives Activity
  recreation without restarting the daemon.
- Rotation/task recreation does not create a second daemon. The app auto-starts
  only while the service has never persisted a run state; an explicit stop (in
  the dashboard, the exit action or the Quick Settings tile) remains stopped
  across task recreation and relaunch until the user starts it again.
- `BOOT_COMPLETED` and `MY_PACKAGE_REPLACED` deliver the service's
  sticky-restore command, never an explicit start command. The service
  reconciles the durable run state exactly as after a `START_STICKY` restart,
  so a persisted stop stays stopped, an expired graceful drain becomes its
  terminal stop instead of a fresh run, and a live drain is re-armed.
  `BOOT_COMPLETED` additionally requires the boot-autostart marker;
  `MY_PACKAGE_REPLACED` resumes a run the package update interrupted. Only a
  user action (the tile or an Activity) may persist a new running intent.
- A non-exported service exposes version 1 of `IRouterControl`.
  Synchronous calls bind a positive generation to the calling app UID
  and PID. Each of four sessions admits up to sixteen outstanding requests
  with increasing IDs. The UI uses a bounded background FIFO. The service
  dispatches only declared operations, retaining the existing native
  validation and service workers. Observer death revokes the session.
- The oneway observer announces immutable results. The owner retrieves
  aligned 16 KiB pages for at most 30 seconds. A session retains at most
  twenty deliveries and 3 MiB. A single result is limited to 1 MiB.
  The log view keeps the newest complete records that fit this limit.
  Created torrent metadata stays in the service. An export ticket refers
  to one creation in one live session and grants no document access.
- Disconnect fails pending operations. An admitted mutation may have
  taken effect, so reconnection restores observation only. The existing
  retry button can renew a lost binding. The OS may reconnect a surviving
  registration after process death. A replacement binding uses fresh
  callback and request authority.
- Service observation is foreground-gated: the activity registers the
  repository listener in `onStart` and unregisters it in `onStop`, and hidden
  fragments are moved to `CREATED` with `setMaxLifecycle`. JNI status/log
  polling therefore stops when the UI is not visible instead of continuing in
  the background.
- The Android JNI CMake graph sets `WITH_BINARY=OFF`, `WITH_TORRENTS=ON` and
  `WITH_UPNP=ON`, builds the common daemon lifecycle plus `UPnP.cpp`, and does
  not link `i2pd_privsep`; `I2PD_NO_PRIVSEP` removes the POSIX supervisor path
  from the Android build. The Android service uses Binder. The C++
  supervisor/log worker and the planned network/storage/crypto workers are
  desktop/OpenBSD/Windows work, not an Android process boundary. `AND-013` and
  `PRIVSEP-012` remain open.
- Snapshots are deduplicated by value in `RouterRepository`; the traffic chart
  samples only while the router is running and only when uptime advances.
- The foreground service uses `specialUse` on API 34+ and `dataSync` only on
  API 29..33. Android 15 caps `dataSync` at six hours per 24 hours and blocks
  it from `BOOT_COMPLETED`; a continuous router must not use it. A timeout
  callback still shuts the daemon down cleanly if a platform ever applies one.
- The legacy manifest `CONNECTIVITY_CHANGE` receiver was removed. It was never
  delivered on the API 29+ baseline; `DaemonWrapper` registers a
  `registerDefaultNetworkCallback` only while the daemon is running.

## UI

- Material 3 DayNight theme with the fixed openi2pd palette (dynamic wallpaper
  colors are deliberately disabled to preserve the official identity),
  light/dark resources and adaptive `layout-w600dp` navigation rail.
- Dashboard shows a state-coloured status card, a single set of lifecycle
  controls, quick actions, live metrics and warnings. The state title uses
  `brand_success`/`brand_warning`/`brand_error` roles as a second cue beside
  text.
- Connections (the renamed network destination) shows connectivity, published
  IPv4/IPv6 addresses, NTCP2/SSU2 and client-service states. Unknown status is
  rendered as `—`, never as a fabricated disabled transport or zero counter.
- Tunnels shows live counts, configuration reload and a graceful-stop
  countdown with a determinate progress bar. The broken session-only
  accept-transit switch was removed; transit is controlled by the persisted
  `notransit` option in Settings.
- Statistics uses the 15-second rates, restores the chart sample cursor across
  rotation, resets stale history after a daemon restart and offers a dashed
  upload series in addition to the colour legend.
- Connections, Tunnels, Statistics, Logs, About and grouped Settings are native
  Views/XML; no Compose, Kotlin, WebView or browser assets.
- Accessibility: section headings, live regions only for discrete state
  changes (not the one-second graceful-stop countdown), 48dp touch targets,
  text scaling, tabular metric figures, non-colour-only state, confirmations for
  destructive actions and bounded lists/charts. Logs expose a live empty state
  and hide the empty RecyclerView from screen readers.
- Tablet/split-screen uses the `w600dp` window-width qualifier and a navigation
  rail; phones use a labelled bottom navigation with a minimum touch height.
  Fragment content is capped by `MaxWidthLinearLayout` (`content_max_width`,
  840dp) and centred instead of stretching cards across a wide panel. The
  toolbar carries the tinted openi2pd mark, screen title and live router-state
  subtitle; detail screens expose an Up affordance and hide duplicate actions.
- A global service banner appears when the bound service disconnects or does
  not bind, with a Retry action. Control capability is derived from the daemon
  lifecycle (`canStart`/`canStop`/`canRestart`/`canGraceful`), not from the
  presentation state alone, so a started router with a failed status snapshot
  remains stoppable.
- `UiFormat.setTextIfChanged` avoids redundant `setText`/re-layout work for
  unchanged fields in the one-second snapshot pipeline. Logs debounce search
  input for 250ms and use a DiffUtil-backed list.
- Dynamic wallpaper colors are disabled so the official openi2pd palette is
  stable in light and dark themes. Backup/device-transfer domains are explicitly
  excluded and Recents screenshots are suppressed.
- Logs use the existing `Log::GetRecent` ring via JNI; no keys or private data.
  The previous `logs_empty` `LinearLayout`/`TextView` mismatch is corrected;
  the container controls visibility and `logs_empty_text` holds the message.

## Visual identity

- The launcher icon is generated from the official vector master
  `assets/branding/symbol.svg`; no raster tracing or embedded bitmap is used in
  the vector layers.
- `mipmap-anydpi/ic_launcher.xml` is an adaptive icon with an opaque
  `@color/ic_launcher_background` (`openi2pd-white`) background and a 108dp
  `drawable/ic_launcher_foreground.xml` layer. The mark is scaled into a 68dp
  box centred in the 108dp layer, inside the 66dp foreground safe zone.
- `mipmap-anydpi-v33/ic_launcher.xml` adds the same adaptive icon with a
  `<monochrome>` layer for themed icons. The themed layer is the 108dp
  `drawable/ic_launcher_monochrome.xml`, using the same safe-zone geometry as
  the foreground.
- No legacy launcher bitmap mipmaps are shipped: minSdk 29 is above the API 26
  adaptive-icon floor, so API 29+ devices use the adaptive descriptor and its
  `-v33` themed variant. The inherited generic `logo.*` mipmaps were removed.
- `drawable/ic_logo.xml` is now the full-colour symbol. The About screen shows
  it on a white rounded plate so the navy/white mark stays legible in both
  light and dark themes.
- The notification and Quick Settings icon is the single-colour
  `drawable/ic_logo_monochrome.xml`; the old `ic_notification_icon.xml` and the
  coloured Quick Settings tile icon were replaced.
- Android 12+ splash configuration lives in `values-v31/themes.xml` and uses
  only platform attributes (`windowSplashScreenBackground`,
  `windowSplashScreenAnimatedIcon`, `windowSplashScreenIconBackgroundColor`,
  `windowSplashScreenAnimationDuration`). No `core-splashscreen` or other
  dependency was added; API 29-30 keep the branded `windowBackground`.
- `values/colors.xml` and `values-night/colors.xml` now carry the semantic
  palette from `assets/branding/colors.md`: primary/on-primary/containers,
  secondary, tertiary, background/surface/on-surface, variants, outline,
  selected, error/on-error/containers, warning, success and chart colors.
  Surface-container roles map to existing palette tokens instead of new brand
  hex values. The canonical `focus` and `disabled` roles are not currently
  declared as Android color resources.
- `themes.xml` wires the expanded Material 3 roles, control highlight/normal/
  activated colors and the branded window background. Dynamic wallpaper color
  is deliberately not enabled: the fixed `brand_*` palette is the sole source
  in both light and dark themes. The launcher icon, splash and notification
  icon are also not dynamically recoloured.
- The user-facing label is `openi2pd` (`app_name` and the About licence
  summary). The Java namespace is `dev.uhden.i2pd.router`; the release
  application ID is `dev.uhden.i2pd`, while service actions,
  configuration/data paths and protocol names remain compatibility
  identifiers.

## Interface language

- The Android UI ships English (`values/`), Spanish (`values-es/`), Russian
  (`values-ru/`) and Simplified Chinese (`values-zh-rCN/`); English is the
  source/fallback. Traditional Chinese is optional only with verified
  `zh-Hant` translations and must not reuse Simplified text.
- `res/xml/locales_config.xml` declares `en, es, ru, zh-CN`;
  `AndroidManifest.xml` references it, and
  `androidResources { localeFilters += ["en", "es", "ru", "zh-rCN"] }` keeps the
  resource split aligned. `values-zh` is intentionally not used because it
  would also match Traditional Chinese.
- Settings uses `AppCompatDelegate.setApplicationLocales` for per-app language;
  an empty locale list follows the system. It never calls
  `Locale.setDefault`, changes `Resources` configuration process-wide or
  mutates the device locale. `UiFormat` uses the active UI locale for
  user-visible numbers; log/token classification keeps `Locale.ROOT`.
- User data (file, torrent, destination and log text) is never translated.
  Native protocol/status tokens remain English, including inside translated
  wrapper sentences.
- `perl android/tools/check-android-locales.pl` is a compile-free guard for
  catalog key/placeholder parity, `locales_config`, locale filters, Fastlane
  allowlist and the override boundary. The manual Android job runs it before
  Gradle.

## Configuration and storage

- `RouterConfigStore` centralizes bounded INI read/write, atomic replacement,
  value validation and hot/restart classification. It caches the bounded file
  text between edits.
- Settings reads and writes that file on a single background executor and only
  updates preferences on the main thread. The autostart marker is also written
  off the main thread; only opening a vendor autostart Activity returns to the
  main thread.
- Existing `i2pd.conf` keys are preserved; no secrets are added to preferences.
- Autostart uses an app-private marker with cache migration.
- The release application ID is now `dev.uhden.i2pd`. Previous package IDs
  require a separate installation (migration tracked as REBRAND-009).

## Validation performed

The latest completed default Android run `51612689906` on
`79cf34a95` passed the arm64-v8a/x86_64 debug and unsigned-release builds,
37 JVM suites/294 tests, debug/release Lint, Javadoc/JNI parity and DEX/JNI
checks; 56 native declarations agree. API 29 UI and production signing were
skipped in that dispatch; their latest executed evidence is release run
`51190994599` on `ebc9f39c1`. The published 4.0.0 final candidate
(`993377e8`) historical lanes are recorded in
[4.0.0 readiness](release/4.0.0-readiness.md). None of these runs validates
the December 2026 worktree fixes or every physical-device behavior below.

- December 2026 static corrections: `SetupPolicy` no longer reads
  `router_state` in the UI process (`SETUP` control query returns the
  router-process decision); SAF `openControl` refuses cross-PID same-UID
  replacement, exports inspect/prune before consuming, and provider document
  ID query failure fails closed; Gradle allows only arm64-v8a/x86_64; the
  wide-layout divider is narrowly annotated for `InconsistentLayout`; and
  manual CI verifies minSdk 29/DEX on unsigned/universal/instrumentation APKs
  and fails on unexpected Lint IDs. These remain Pending CI/device evidence.

- An earlier revision of the Java sources compiled with
  `:i2pd:compileDebugJavaWithJavac` using JDK 25, source/target 25,
  compileSdk 37. That was a real Gradle/javac run, not a claim about resource
  linking or APK packaging. The lifecycle/FGS/settings review edits made after
  that run have only been inspected statically; they need a fresh compile in
  CI.
- A historical standalone Java 25 probe passed javac/D8/R8 checks; the
  AGP-resolved D8/R8 path for the current app is still a CI obligation. See
  `docs/android-java25.md`.
- All Android XML resources parse with `xmllint`; no Python or ElementTree runtime check is required.
- The visual-identity pass added the brand icon, splash, palette and About
  logo. All `android/app/src/main/res/**/*.xml` files parse with `xmllint`
  after those edits; a local resource-reference scan found no missing
  `drawable`, `layout`, `menu`, `mipmap`, `xml`, `color`, `dimen`, `string`,
  `bool` or `id` references, and `git diff --check` was clean. These are static
  checks only: AAPT2 resource linking, PNG crunching, Lint and APK packaging
  were **not** run.
- Pure-JVM tests under `android/app/src/test/` cover the native parsers, state
  mapping/control enablement, INI value validation and immutable snapshot/log
  bounds. An instrumentation smoke test under `androidTest/` binds and unbinds
  the non-exported service without starting the daemon. Running
  `:i2pd:testDebugUnitTest` reached resource linking but AAPT2 timed out in this
  container, so no test result is claimed. CI should run both test tasks.
- JNI strings are decoded from ordinary UTF-8 to UTF-16 before `NewString`;
  data-directory access is mutex-protected and a native start failure is
  returned to Java. These are static changes; the malformed/4-byte/NUL cases
  and the native link are not device-tested.
- `assembleDebug`, Android Lint, JNI/NDK link, emulator/device lifecycle,
  notification/FGS behavior, rotation, TalkBack and visual comparison were
  **not** run here. Do not mark them validated.

## Pending

The 4.0.0 final candidate closed the build, JVM, Lint and API 29 emulator
checks below for that revision; the following remain open for later changes or
physical-device coverage:

- CI: `:i2pd:assembleDebug`, `:i2pd:testDebugUnitTest`,
  `:i2pd:connectedDebugAndroidTest` (device/emulator; includes
  `RouterServiceLifecycleTest` and `MainActivityNavigationTest`) and
  `:i2pd:lintDebug` on each new revision.
- AAPT2/APK: link the adaptive icon (`mipmap-anydpi`/`-v33`), `<monochrome>`
  layer and `values-v31` splash attributes; inspect the packaged resources and
  install the APK on API 29/30 and API 31+/33+ (adaptive/themed icon).
- Lint: run `IconLocation`, adaptive-icon, monochrome, splash-screen, NewApi
  and unused-resource checks; the palette intentionally defines tokens that
  current views do not yet consume.
- Device: verify launcher masks/crops, the Android 12+ splash on light and dark
  themes, themed icons, notification small
  icon, Quick Settings tile tint and the About logo in both themes.
- Device: FGS start/stop/restart, the `specialUse` type on API 34+,
  rotation, process death, notification permission, boot/autostart
  restrictions, TalkBack and font scaling. A Play-distributed build needs the
  Play Console `specialUse` declaration; F-Droid has no such declaration step.
- Device: second UI pass — Logs empty state and debounce, service banner/Retry,
  Connections navigation, lifecycle controls during `startFailed`/`stopping`,
  840dp tablet content width, graceful progress, dashed chart series and
  light/dark toolbar tint. `MainActivityNavigationTest` now opens Logs and
  asserts `logs_empty_text`; historical API 29 UI run `51190994599` passed on
  `ebc9f39c1`, while December 2026 changes remain pending a current device run.
- Confirm Java 25/D8/R8 behavior for the final APK and any AGP/Kotlin toolchain
  migration beyond AGP 10.
- Verify UI and router death independently, remote callback revocation,
  rotation, expired drains, foreign-UID denial and SAF recovery on devices.

## Multiprocess and SAF lifecycle continuation (static)

The router, Quick Settings tile and boot receiver share the private
`:router` process and the authoritative `router_state` preferences.
The Activity uses `router_presentation` only for its permission hand-off.
The legacy pending-autostart bit carries no run authority and is ignored.
First launch checks the persisted intent inside the service, even after
a delayed permission response. The service retains `stopWithTask="false"`.
All processes share the application UID, network permission and SAF
authority. Separate heaps provide crash containment. Android
`isolatedProcess` would lose network permission and persisted grants.
Device verification remains pending.

SAF hardening in this increment: tree selection validates `isTreeUri` and real
read/write grants, releases a replaced persisted grant, exposes detach, and
persists/releases the export target grant. Close/release calls no longer retire
the broker on a client-side timeout; the broker queues descriptor close through a
reaper, cancels one operation without killing the process, verifies created
document names and truncates exports to zero before writing. JNI inbound strings
use UTF-16→UTF-8 decoding with NUL/surrogate rejection; start diagnostics are
bounded. The SAF broker still maps the full native library before applying its
seccomp filter; moving that helper to a minimal library and adding a session-scoped
AIDL contract remain pending.

Every read of the payload-storage state is service-owned too. The grant map,
the live `UriPermission` query and the bounded broker re-arm happen on
`RouterService`'s SAF lane (`readTorrentStorageStatus`); the torrent screen only
renders the fixed diagnostic it receives on the main thread, fenced by its view
generation. The UI never asks the system for URI permissions itself.

## Manual Android CI matrix (prepared)

The main job targets both 64-bit Android ABIs in one Gradle selection.
The optional emulator job runs on x86_64 alone. The table describes the
configured checks. Each revision needs its own workflow and device evidence.

| Axis | Values | Current coverage |
|---|---|---|
| Build type | debug, release (unsigned), AAB | the manual job builds debug and unsigned release APKs and Lint for both; AAB remains deferred because ABI splits and bundle packaging need an explicit policy |
| ABI | arm64-v8a, x86_64, universal | Gradle accepts only the two 64-bit ABIs with offsets 3/4 and universal 5; 32-bit ABIs fail closed because the native/vcpkg mapping is absent. The main job verifies arm64-v8a and x86_64 debug/unsigned-release splits plus universal and instrumentation APK DEX/minSdk checks |
| API device | 29, 33, 36/37 | the opt-in `android_ui` dispatch input adds an API 29 x86_64 emulator lane running `connectedDebugAndroidTest`; the 4.0.0 candidate recorded a passing API 29 UI run |
| Java/D8/R8 | JDK 25 compiler, class-file 69, AGP-selected D8/R8, release R8 | the manual job asserts class-file 69, probes the AGP-selected D8/R8 at `--min-api 29`, and checks DEX 039 without surviving record/type-switch bootstraps; release minification remains disabled |
| NDK/CMake | r30 `30.0.16248370`, CMake 4.1.2, C++23 JNI | separate dependency triplets and JNI links for each 64-bit ABI |
| Resources | API 29 baseline, API 35+ edge-to-edge, API 37 target | AAPT2 locale and APK asset checks on each required split |

Required manual lanes:

1. Toolchain: `./gradlew --version`, `javaToolchains`, `check-config.sh`,
   `check-android-locales.pl`; assert the exact JDK 25 compiler and class-file 69.
2. JVM/Lint: `testDebugUnitTest`, `lintDebug`, `lintRelease`; publish text/XML
   reports rather than relying on an intermediates path.
3. Verify the ELF architecture of the JNI and shared C++ libraries, JNI
   exports, DEX header, certificates and locales on all four required APKs.
4. Device: `connectedDebugAndroidTest` on API 29 and a current API, including
   SAF provider faults, service lifecycle, broker death/rebind and negative
   seccomp checks. The `android-ui` job (dispatch input `android_ui`) prepares
   the API 29 x86_64 lane with sdkmanager/avdmanager.

Known tool limitations must remain explicit: Java 25 source/class-file support
by the AGP-resolved D8/R8 is assumed until the CI class-file/DEX checks pass;
core-library desugaring is disabled, so JDK library APIs newer than the API 29
bootclasspath are unavailable; virtual threads, `ScopedValue`,
`StructuredTaskScope`, `SequencedCollection` and similar APIs are not available
on ART; R8 shrinking is disabled, so release R8 rules are not exercised; and
Lint warnings such as `UnusedResources`/`SetTextI18n` are not errors unless the
Lint policy is tightened.

## Native GUI continuation (2026-10-21, static)

The dashboard now exposes the native router status/error detail and a Reseed
action gated by connected/not-reseeding state. Settings can edit the listening
port through the existing validator and restart apply mode, and links to the app
notification settings with an enabled/disabled summary. Statistics shows both
instantaneous and 15 s rates plus the retained chart peak. Logs apply
minimum-severity filtering (Warn includes errors), wrap filter chips, announce
the summary and group each row into one screen-reader stop. I2PSnark has
validated Start all/Stop all/Reannounce all controls and shows the selected
session name; SAF selection/export labels use the active UI resource catalogue.
The address-book title survives recreation and the fragment container receives
an accessibility pane title.

Still open: per-tunnel inventory and live accept-transit control, SAF source
seeding/import-after-create, queue/bandwidth policy, notification live counters,
ViewModel-owned traffic history, process-wide daemon ownership, rotated
restart/apply banners, and current device/API instrumentation evidence.
`UiContractTest` and the pure JVM filter/format/command tests are part of the
historical `51612689906` 294-test JVM run on `79cf34a95`; the December 2026
worktree changes remain pending fresh CI/device execution.


## Native GUI Material 3 continuation (2026-10-26, static)

The router, configuration, connections (network), tunnels, statistics, logs and
I2PSnark screens were reviewed against the M3/adaptive/accessibility contract.
The following corrections are implemented by static analysis only:

- **Programmatic rows.** Torrents, address book and runtime administration
  build their rows in Java. `UiFactory` now owns the shared contract: 48dp
  minimum touch target, logical padding, a centred `MaxWidthLinearLayout`
  column (`content_max_width`, 840dp phone content / 1000dp at `w600dp`) and a
  one-utterance content/state description. Previously those screens used a
  hard-coded 16dp inset, no width cap and TalkBack read each line separately.
- **Typed I2PSnark row.** `TorrentRow` is a bounded record decoder for the
  `TORRENTS` snapshot (id/name/status/error/hash/magnet/counters/percent/ETA).
  The fragment no longer concatenates raw map lookups, a malformed hash or
  magnet is dropped, counters are clamped, an invalid id is rejected and the
  daemon's fractional `std::to_string(double)` percentage is parsed as a bounded
  double and rounded (integer parsing silently returned 0 for every row). The
  actions dialog is titled with the torrent name so the 14 verbs cannot be
  applied to the wrong row, and the private badge and error join the TalkBack
  description. `TorrentRowTest` pins the decoder on the JVM.
- **SAF authority runs off the UI thread.** Selecting or detaching a payload
  tree commits the grant map and may round-trip to the provider. Both now run
  on the service's SAF worker (`RouterService.selectPayloadTree` /
  `detachPayload`), report a typed boolean on the main thread and are ignored
  after the fragment view is gone. The former `SharedPreferences.commit()` and
  provider calls ran directly in the picker/row callback.
- **Rotation and process restart.** `TorrentsFragment` restores the selected
  session, import tunnel and SAF grant identity from instance state; it no
  longer reopens the session picker on every rotation and cannot render one
  tunnel's rows under another tunnel's name.
- **Accessibility.** Address-book rows announce name, destination and the
  blindable marker (the former hard-coded `(blinded)` string is now a
  translated `address_book_blinded` resource). The graceful-stop countdown is
  no longer a live region, so TalkBack does not announce it every second.
- **Notification.** The foreground notification offers Graceful stop while the
  router runs and Cancel graceful stop while it drains; both use the existing
  typed service actions. It is `setOnlyAlertOnce` and immediate, so a
  one-second status update never re-alerts.
- **Navigation.** Secondary entries (logs, about, I2PSnark, address book,
  runtime administration) are hidden while a detail screen is open, and
  `showDestination` hides every known fragment tag. Opening a second detail
  would silently replace the first and lose the back target.
- **Theme.** `Theme.Material3.DayNight.NoActionBar` keeps the fixed openi2pd
  role table; `values-night/colors.xml` defines the matching dark value for
  every light color resource, and `forceDarkAllowed=false` prevents the
  platform from re-darkening the branded surfaces. `UiContractTest` now asserts
  that the resolved `colorSurface` equals `brand_surface` in both modes and
  that the night surface differs.

Still open: per-tunnel inventory and live accept-transit control, a config
search/editor beyond the validated preference subset, a two-pane tablet detail
layout for logs/torrents, queue/bandwidth policy, notification live counters,
ViewModel-owned traffic history and a process-wide daemon owner. The API 29
emulator lane executed successfully on the 4.1.0 release candidate
(`51190994599`), but it was skipped by the latest default `79cf34a95` run and
has not yet executed for the December 2026 worktree changes; instrumentation,
TalkBack and visual results remain manual evidence.


## Internationalization completion (2026-10-26, static)

Android ships `values`, `values-es`, `values-ru` and `values-zh-rCN` with exact
key parity. Counts use `<plurals>` (`logs_summary`, `torrent_count`,
`torrent_session_count`, `runtime_admin_reseed_status`) and
`getQuantityString`. Spanish supplies one/many/other, Russian supplies
one/few/many/other and Simplified Chinese `other` only. Placeholders are
positional, and `android/tools/check-android-locales.pl` now validates plural
arity, per-quantity placeholders, non-positional conversions and references
from `src/test`/`src/androidTest` as well as `src/main`.

User-visible validation errors carry resource ids through
`TorrentControl.UserMessageException`; `torrent_creation_failed_unknown`,
`torrent_create_source_invalid` and `torrent_operation_failed_generic` replace
hardcoded English. The log row uses `log_row_description`, the foreground
notification channel has a translated name and description, the tracker label
is no longer the English token, and Russian uses `роутер`/`пересев`
consistently. `LocaleResourceTest` asserts that `zh-TW`/`zh-Hant`/`zh-HK` fall
back to English and that Russian selects distinct one/few/many forms.

No AAPT2, Gradle, Lint or device run exists for these changes.

## See also

- [android java25](android-java25.md)
- [android jni status](android-jni-status.md)
- [saf storage](torrent/saf-storage.md)
- [process capabilities](security/process-capabilities.md)

## Deferred restart continuation

AND-024 replaces restart polling with one cancellable continuation. The wrapper
signals readiness only after the prior start finishes cleanup; Stop or a newer
request invalidates the ticket even after it was queued. Service-owner authority
is checked before taking the wrapper state monitor, and admission is a short
state transition. Thread launch and completion occur outside that monitor.
RouterService keeps restart intent pending until completion, preventing the
intermediate stopped state from retiring the service. Thread-launch failures
unwind the running flag. Framework-free JVM regressions are prepared; JNI/device
behavior remains pending. A permanently blocked native start leaves one pending
request until cancellation instead of manufacturing a timeout failure.

## Accessibility and Java 25 guard continuation (2026-11-04, static)

Metric label `TextView`s in the dashboard, statistics, tunnels and network
layouts now declare `android:labelFor` for their value view, so a screen
reader announces the label and number together. `UiContractTest` checks the
association on the manual device lane, and `java25-probe/check-config.sh`
requires the attribute plus a resolvable target. The same probe rejects Java
21 `SequencedCollection` methods, `String.stripIndent`, `Math.clamp` and
`Thread.threadId` in main/instrumentation sources, with a positive/negative
self-test; unit tests under `src/test` remain on the build JDK. AAPT2, Lint,
device and TalkBack evidence remains pending.

## Dialog view and selected-tunnel authority

Address-book, runtime administration, settings restart and torrent dialogs
capture an opaque view token when constructed. Teardown revokes it before
framework dismissal; clicks recheck current view and mutation admission.
Torrent forms additionally capture the selected tunnel index/name. Their
bounded eight-dialog registry preserves parent forms under rating, priority
and piece-size choices, while administrative forms retain replacement
semantics. Custom validation buttons use the same captured owner as built-in
listeners. Pending SAF picker ownership remains separate from dialog lifetime.

`UiDialogEpochTest` prepares stale-view, replacement, nesting and retirement
controls; `UiDialogLifecycleTest` prepares fragment recreation checks without
submitting daemon commands. These tests have not run. Android manual CI and
device validation remain required; the Java 25 source target is unchanged.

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

The [4.2.0 Android build](https://github.com/daviduhden/openi2pd/actions/runs/52054829465)
covered arm64-v8a and x86_64, JVM tests, Lint, JNI checks and the API 29
emulator. The [production signer](https://github.com/daviduhden/openi2pd/actions/runs/52060925355)
signed the arm64 APK with the existing certificate. Physical devices,
third-party document providers and in-place updates need separate checks.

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

See [Java 25](android-java25.md) for class-file and DEX checks, JNI
requirements and library APIs unavailable on Android.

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
library desugaring is disabled. The UI uses Material 3 Views.

## Presentation architecture

```text
MainActivity (AppCompatActivity)
  ├── DashboardFragment
  ├── NetworkFragment
  ├── TunnelsFragment
  ├── StatisticsFragment
  ├── SettingsFragment (PreferenceFragmentCompat)
  ├── LogsFragment (RecyclerView)
  ├── AddressBookFragment, TorrentsFragment, RuntimeAdminFragment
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
  supervisor and worker profiles apply to desktop builds. See
  [process capabilities](security/process-capabilities.md).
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
- Dashboard shows a color-coded status card, a single set of lifecycle
  controls, quick actions, live metrics and warnings. The state title uses
  `brand_success`/`brand_warning`/`brand_error` roles as a second cue beside
  text.
- Connections (the renamed network destination) shows connectivity, published
  IPv4/IPv6 addresses, NTCP2/SSU2 and client-service states. Unknown status is
  rendered as `—`, never as a fabricated disabled transport or zero counter.
- Tunnels shows live counts, configuration reload and a graceful-stop
  countdown with a determinate progress bar. Use the persisted `notransit`
  option in Settings to control transit.
- Statistics uses the 15-second rates, restores the chart sample cursor across
  rotation, resets stale history after a daemon restart and offers a dashed
  upload series in addition to the color legend.
- Connections, Tunnels, Statistics, Logs, About and grouped Settings are native
  Views/XML; no Compose, Kotlin, WebView or browser assets.
- Accessibility: section headings, live regions only for discrete state
  changes (not the one-second graceful-stop countdown), 48dp touch targets,
  text scaling, tabular metric figures, state labels, confirmations for
  destructive actions and bounded lists/charts. Logs expose a live empty state
  and hide the empty RecyclerView from screen readers.
- Tablet/split-screen uses the `w600dp` window-width qualifier and a navigation
  rail; phones use a labeled bottom navigation with a minimum touch height.
  Fragment content is capped by `MaxWidthLinearLayout` (`content_max_width`,
  840dp by default, 1000dp for wide windows). The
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
- Logs use the native ring via JNI. Treat every export as sensitive.

## Visual identity

- The launcher icon is generated from the official vector master
  `assets/branding/symbol.svg`; no raster tracing or embedded bitmap is used in
  the vector layers.
- `mipmap-anydpi/ic_launcher.xml` is an adaptive icon with an opaque
  `@color/ic_launcher_background` (`openi2pd-white`) background and a 108dp
  `drawable/ic_launcher_foreground.xml` layer. The mark is scaled into a 68dp
  box centered in the 108dp layer. Check cropping with different launcher masks.
- `mipmap-anydpi-v33/ic_launcher.xml` adds the same adaptive icon with a
  `<monochrome>` layer for themed icons. The themed layer is the 108dp
  `drawable/ic_launcher_monochrome.xml`, using the same safe-zone geometry as
  the foreground.
- No legacy launcher bitmap mipmaps are shipped: minSdk 29 is above the API 26
  adaptive-icon floor, so API 29+ devices use the adaptive descriptor and its
  `-v33` themed variant. The inherited generic `logo.*` mipmaps were removed.
- `drawable/ic_logo.xml` is now the full-color symbol. The About screen shows
  it on a white rounded plate so the navy/white mark stays legible in both
  light and dark themes.
- The notification and Quick Settings icon is the single-color
  `drawable/ic_logo_monochrome.xml`; the old `ic_notification_icon.xml` and the
  colored Quick Settings tile icon were replaced.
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
  icon are also not dynamically recolored.
- The user-facing label is `openi2pd` (`app_name` and the About license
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
  require a separate installation.

## Verification by platform

Use the [validation matrix](ci/VALIDATION-MATRIX.md) to identify the
release build and optional emulator run. For changes to the service,
verify these behaviors on the intended Android version.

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
- Exercise empty log views, connection recovery and navigation after
  rotation. Check the tablet layout in both orientations.
- Verify UI and router death independently, remote callback revocation,
  rotation, expired drains, foreign-UID denial and SAF recovery on devices.

## Process ownership and storage

The router, Quick Settings tile and boot receiver share the private
`:router` process and the authoritative `router_state` preferences.
The Activity uses `router_presentation` only for its permission hand-off.
The legacy pending-autostart bit carries no run authority and is ignored.
First launch checks the persisted intent inside the service, even after
a delayed permission response. The service retains `stopWithTask="false"`.
The presentation, router and `:torrent_storage` processes share the
application UID. Separate heaps contain crashes but do not grant different
network permissions. The [SAF broker](torrent/saf-storage.md) enforces
operation ownership and tracks grants. The service queries storage
status off the UI thread. A provider timeout can leave the outcome of
a write unknown, so a reconnect must never replay it automatically.

The `:su3_verifier` service uses `android:isolatedProcess="true"`.
It has a separate UID and receives no document grants. Keep verification
separate from any operation that publishes an imported archive.

## Restart during cleanup

The wrapper handles a deferred restart with one cancellable continuation. It
signals readiness only after the prior start finishes cleanup; Stop or a newer
request invalidates the ticket even after it was queued. Service-owner authority
is checked before taking the wrapper state monitor, and admission is a short
state transition. Thread launch and completion occur outside that monitor.
RouterService keeps restart intent pending until completion, preventing the
intermediate stopped state from retiring the service. Thread-launch failures
unwind the running flag. A permanently blocked native start leaves one pending
request until cancellation instead of manufacturing a timeout failure.

## Accessibility and API compatibility

Metric label `TextView`s in the dashboard, statistics, tunnels and network
layouts now declare `android:labelFor` for their value view, so a screen
reader announces the label and number together. `UiContractTest` checks the
association on the manual device lane, and `java25-probe/check-config.sh`
requires the attribute plus a resolvable target. The same probe rejects Java
21 `SequencedCollection` methods, `String.stripIndent`, `Math.clamp` and
`Thread.threadId` in main/instrumentation sources, with a positive/negative
self-test. Unit tests under `src/test` run on the build JDK. Check spoken
output with TalkBack on a device.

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
submitting daemon commands. Review the instrumentation report for the
exact APK before relying on lifecycle behavior.

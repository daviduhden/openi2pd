<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: Android presentation and process ownership.
-->

# Android architecture and Material 3 Views

This reference describes the published 4.3.0 Android application. The
[Android user guide](user-guide/android.md) covers the signed 4.3.0 app and
maps the earlier 4.2.0 labels to the current navigation.

The original Android import came from PurpleI2P/i2pd-android 2.61.0,
commit `f8633c6edc0246db310f98df3a178d19dff40810`. The app now builds
the C++23 router in this repository. The [build guide](devs/building/android.md)
covers the native dependency prefixes and ABI splits. The
[Java 25 reference](android-java25.md) covers the compiler, DEX and
runtime requirements.

## Process ownership

| Process | Owner and responsibilities | Boundary |
|---|---|---|
| Default application process | `MainActivity`, fragments, `RouterViewModel`, `RouterRepository` and `RouterControlClient` | Presents snapshots and submits reviewed operations through private AIDL |
| `:router` | `RouterService`, `DaemonWrapper`, embedded router, notification, boot receiver and Quick Settings tile | Owns durable run intent, native lifecycle and control sessions |
| `:torrent_storage` | `TorrentSafStorageService` | Owns provider descriptors, enforces per-caller operation grants and applies storage-specific socket restrictions |
| `:su3_verifier` | `Su3VerifierService` | Isolated UID for bounded archive verification, with no document grants or publication authority |
| `:irc_session` | `IrcSessionService`, when built and opened | Separate isolated UID per foreground connection. Receives byte arrays from a single caller and runs the IRC state machine. |

The first three processes share the app UID, its storage and its Android
network permission. Process boundaries separate heaps and contain some
failures. A compromised process with the same UID can still have access
to shared app resources. The isolated verifier and IRC parser each run
under their own UID. The presentation process retains the checked local
socket, renders IRC messages and handles mail and its document picker.
See [Android process capabilities](security/process-capabilities.md#android)
for the scope of each restriction and the remaining device evidence.

The JNI CMake graph enables torrents and UPnP and disables the standalone
daemon and terminal client. `I2PD_NO_PRIVSEP` excludes the desktop POSIX
supervisor path. The app uses Binder for local administration. The
launcher accepts reviewed magnet and torrent document requests. Android
protects the exported tile with `BIND_QUICK_SETTINGS_TILE`. The router,
storage, IRC and verification services are private.

## Run state and recovery

`RouterService` is a started and bound foreground service with
`stopWithTask=false`. The service, tile and boot receiver share
`router_state`. The activity uses `router_presentation` for setup,
permission handoff and display choices. A pending permission decision
can prompt a first-launch request. The service rechecks durable run
intent before it starts a router.

| Event | Decision |
|---|---|
| Fresh setup | Start only if no earlier durable choice supersedes the first-launch request. |
| Explicit stop or exit | Retain the stopped choice across relaunch, rotation and process recreation. |
| Graceful stop | Persist the drain phase and deadline. Resume a live countdown or finish an expired drain. |
| Boot | Require the boot preference and reconcile the existing request to run. |
| Package replacement or sticky service restore | Reconcile the saved state. A previously stopped router stays stopped. |

The service selects `dataSync` on API 29–33 and `specialUse` on API 34
and later. The main handler owns the graceful-stop deadline. It queues
native shutdown on the worker. `ServiceOwnerEpoch` orders work across
service instances so an earlier owner cannot submit a late mutation
after retirement. `DaemonWrapper` publishes `stopping` before teardown.
A restart that arrives during cleanup retains one cancellable
continuation. A newer request or Stop revokes it. The intermediate
stopped state must not retire the service before that decision.

The app requests notification permission on API 33 and later. The
bundled configuration enables UPnP. On API 37 and later, local network
access gates gateway discovery. The router uses a Wi-Fi multicast lock
for SSDP and a default network callback while running. Denying gateway
access leaves the other router functions available.

## Bindings and observation

`RouterRepository` owns the connection across activity recreation.
Each binding registration has its own callbacks and a ten-second
deadline. The repository can make four delayed retries, starting at
250 ms and doubling each time. A stable connection resets the budget
after 30 seconds. An explicit retry can renew an exhausted binding.
Disconnect clears snapshots and logs and fails pending callbacks.
A mutation admitted before the loss may already have taken effect.
Reconnection restores observation. Check the current state before
submitting another mutation.

The visible activity registers a listener in `onStart` and removes it
in `onStop`. Hidden destination fragments move to `CREATED`. The
service serializes status and log work and schedules its next poll
after completion while listeners remain. The repository deduplicates
snapshots by value. Screens observe immutable state through their view
lifecycle. See [JNI and Binder contracts](android-jni-status.md) for
limits, parsing and callback ownership.

## Navigation and presentation

The development UI uses Material Components for Android 1.14.0 and
`Theme.Material3Expressive.DayNight.NoActionBar`. The main destinations
are Home, Network, Tunnels, Torrents and More. Home shortcuts can open
a tool directly. More groups Statistics, Settings, Logs, Address book,
I2P mail, IRC over I2P (development builds with `WITH_IRC`), Runtime
administration and About. Keep destination IDs and back-stack names stable
across resizing and activity recreation.

Static launcher shortcuts are registered through `res/xml/shortcuts.xml`
using the `android.app.shortcuts` metadata on `MainActivity`. The five
entries (`home`, `torrents`, `mail`, `irc` and `settings`) have localized
short and long labels in all four catalogs and reuse existing theme-tinted
drawables (`ic_dashboard`, `ic_transfers`, `ic_mail`, `ic_irc` and
`ic_settings`). Each declares an explicit
`org.openi2pd.router.action.OPEN_*` intent targeting `MainActivity`.
`MainActivity` consumes each action once, persists a pending action across
rotation/async setup decisions and routes Home, Torrents, Mail (when built),
IRC (when built) and Settings safely after setup resolves. No home-screen app
widget is implemented; `Widget.OpenI2Pd.*` resource names are Material
component styles, not app widgets.

`UiWindowLayout` applies system bar, display cutout and keyboard insets
once at the activity root. It observes separating and occluding folds
with the [Jetpack WindowManager Java adapter](https://developer.android.com/reference/androidx/window/java/layout/WindowInfoTrackerCallbackAdapter)
while the activity is started. A new callback instance on each start
rejects late deliveries from the previous registration. Both
`window` and `window-java` are pinned to 1.5.1. The test variant also
uses `window-testing` at that version.

`UiPanes` works in window coordinates. It subtracts the measured
rail and divider before allocating space to the tool list.

| Available space | Layout |
|---|---|
| Flat window | A tool opened from Home or More keeps the list alongside the detail when it can reserve 288 dp for the list and 420 dp for the detail. Back returns to the original destination. |
| Two usable sides of a book fold | The rail stays on the start side. The toolbar, service banner and current screen use the other side. When the rail leaves at least 216 dp for the list and the detail has 320 dp, the list can also open a shortcut above a primary destination. |
| More without a selected tool | Present the list as the current screen. Back still returns to Home. |
| Setup, bottom navigation or insufficient width | Constrain the shell to the widest uninterrupted region. |
| Horizontal separation | Choose the tallest uninterrupted region after keyboard and system insets. |

These are content-specific minimums. A device can change posture without
changing the window size class. The geometry tests cover inset offsets,
RTL, multiple folds and a zero-width crease. `MainActivityNavigationTest`
publishes a synthetic posture change while a Statistics view is active.
Restarting the listener clears the previous hinge. A display change
while the activity is stopped may produce no replacement event.
Device coverage still needs to include actual sensors and dialog windows.

For network, family, log-window and address book edits, `AdminReply`
matches the action and status after JNI checks the native frame length.
A pending write may still finish. For network and family changes the
screen also reads back the saved state. A pending or unconfirmed write
never starts an automatic retry. Torrent snapshots have a different
schema from tunnel-bound import and mutation receipts.

`AdaptiveGrid` measures visible children in logical
order, scales minimum widths with text size, matches row heights and
expands a partial row. Resizing must preserve the current tool and
form state. Check fold postures, split screen and large text on devices.

Programmatic screens use `UiFactory` support/section/empty/loading and
error components plus theme-aware danger buttons based on the error
roles. Technical protocol tokens stay in `translatable="false"` resources
where they are not user prose. The Address book export controls map to the
existing `HOSTS-EXPORT` wire command through `HostsExportFilter`; the raw
protocol grammar is no longer typed into the form. Torrent page and filter
inputs use inline field errors and bounded validation through
`TorrentInputPolicy`.

Logs and Settings give the list an initial height of 240 dp during
scroll measurement. The list grows when space permits. A short window
can scroll the search field and controls above the list, including
while the keyboard is visible. Network status labels and tunnel actions
stack when their translated text needs more room.

`UiAppearance` reads system, light, dark and OLED choices before
inflation and applies the corresponding theme overlays. High contrast uses
the canonical `high-contrast` theme set and takes precedence over optional
dynamic color. Dynamic color retains the brand accent. OLED uses the
canonical `oled` theme set: background, surface and the lowest container are
pure black while raised containers, outlines and semantic accents remain
distinct. The Android `brand_surface_container*` resources map to the
canonical `surface-container*` tokens (`brand_surface_container` is `#DCE7EF`
in light and `#273746` in night); no independent hex values are added.
Motion requires both Android animators and the app's motion preference. The
status card shows text throughout startup and shutdown. Its indeterminate
indicator appears only during published transitions when motion is enabled.

The branding inputs are `assets/branding/symbol.svg` and the canonical
application/icon families under `assets/branding/icons/`:
`icons/app/openi2pd-*.svg` share the 64×64 navy plate with canonical symbol
geometry and an additive badge, while `icons/scalable/*.svg` and
`icons/monochrome/*.svg` contain 48 semantic icons each. Android launcher
foreground/background, the API 33+ monochrome layer, splash, toolbar,
notification and Quick Settings marks derive from `symbol.svg`
(`ic_launcher_foreground`, `ic_launcher_monochrome`, `ic_logo`,
`ic_logo_monochrome` and `bg_logo_plate`). Action and shortcut drawables are
Android Material-style `vector` resources tinted with theme attributes (for
example `ic_dashboard`, `ic_transfers`, `ic_mail`, `ic_irc` and
`ic_settings`); they are not all generated exports of the canonical
scalable/monochrome families, and the static validator deliberately skips
generic theme-tinted UI action drawables. The adaptive launcher uses a
foreground layer and an opaque canonical background plate; API 33 adds the
monochrome layer. The splash uses platform attributes on API 31 and later.
Notification and Quick Settings tile icons use the monochrome symbol. Keep
launcher and wallpaper-dependent surfaces distinct. The toolbar uses the
theme-tinted monochrome symbol; About uses `ic_logo` on `bg_logo_plate` with
semantic text roles and preserved license/attribution text. Follow the
[brand guidelines](design/BRAND-GUIDELINES.md#android-material-3-expressive-rules),
[design-system role mapping](design/DESIGN-SYSTEM.md#role-mapping-to-android-material-3-expressive)
and [iconography](design/ICONOGRAPHY.md#platform-mapping); no runtime icon
font, downloaded asset, or hardcoded non-palette color is permitted. Store
metadata and screenshots follow the branding and screenshot hygiene rules.

## Traffic and accessibility

Home and Statistics share an activity-scoped `LiveTrafficHistory`.
They consume the same status stream. Neither screen starts a timer or
opens another control session to populate the chart.

- Record at most one pair of observed 15-second rates per router
  uptime second. A gap of 120 seconds or more, lost status or uptime,
  a retired connection or a decreasing uptime or byte total clears
  the session. Gaps within a retained session stay unmeasured.
- Keep at most 86,400 seconds. Allocate minute blocks on demand.
  At most 1,441 blocks cover the partial first and last minutes.
  Drop expired samples even in a partially retained block.
- Project 1, 5 or 15 minutes or 1, 6 or 24 hours into 60 points.
  Complete minutes have cached summaries. Each direction counts
  its own observations. Compute the mean and peak from observed rates
  before grouping. Preserve measured zero and break the line around
  incomplete points.
- Display closed native periods separately. Save the selected range,
  period and details visibility on recreation. Keep rate samples out of
  saved instance state. The optional native archive has its own
  [retention setting](user-guide/android/recovery.md#local-history).

Use `android:labelFor` on the label immediately before a metric value.
Keep changing values out of live regions that would announce every
sample. State changes and warnings have their own text. Traffic uses
solid and dashed series, an accessible chart description and textual
rates. Test focus order, wrapping, touch targets, contrast and spoken
output with the four locales and font scaling up to 200 percent.

## Dialogs, configuration and privacy

Activity confirmations use a single-use `UiConfirmationAuthority`
ticket. Dismissal, replacement, stop, destruction and session changes
invalidate it. Check that the exact dialog is still showing before
consuming the ticket and rechecking command eligibility. The dashboard
editor and chart period selector also check the current view and
dialog before applying a choice. Settings, mail,
address book, runtime administration, About and torrent dialogs use
`UiDialogEpoch`. Torrent forms also capture the selected session.
Nested choices may retain their parent form. Pending document pickers
have a separate lifetime.

Network and timed log controls use `UiTransientDialogs` to capture
the current session before a service request. A stop, disconnect or
router session change closes the review. An outstanding request can
release its original button when it finishes. Its old token cannot
authorize another dialog or command. Administration and Address book
also distinguish outstanding work from permission to open a review.
Their `UiFactory.review` listeners check window visibility when the
main queue delivers each action, including after a replacement.
Closing a hosts review releases its unused ticket. An accepted export
passes the ticket to the outstanding document picker.

Settings restart admission is separated into `SettingsRestart`: the view
token, resumed/not-state-saved state, view availability and router state
must allow the prompt. An editor that is still closing defers the prompt
instead of stacking a dialog, and switches and list choices use the same
path as text preferences. Logs, Address book and Runtime administration
hold view-owned capture claims through `UiAppearance.acquirePrivate` and
release them from `onDestroyView`; overlapping screens keep the window
protected until the last claim leaves. On Android 17 and later Settings
reports local-network permission status and offers re-request or system
app-settings recovery without changing the manifest permission or service
rules.

Technical fields request a suitable keyboard and preserve pasted
characters for validation. Their input limit leaves space for one
extra Unicode code point. Validate the original length before trimming
so an overlong destination, port or percentage cannot become a valid
prefix.

Logs and Settings keep search text in memory across rotation. The
Logs limit is 256 characters and the Settings limit is 80. Settings
keeps the active draft and cursor in memory when the activity stops
and requires a new editor window before the operator can save it.
Keep search text, draft values and pending approvals out of saved
instance state.

`RouterConfigStore` validates bounded INI input and applies atomic file
replacement. Listening-port settings normalize the symbolic `auto` value
case-insensitively and strip leading zeros: saving `auto` writes native `0`,
a stored `0` or legacy symbolic value displays as `auto`, and `04444`
displays as `4444`; values above `65535` or non-numeric text are rejected
(`RouterConfigStoreTest` covers the pure-JVM normalization; device validation
remains pending). The bundled Android `i2pd.conf` comment documents
`reseed.zipfile` as a local ZIP path only, not an HTTPS URL; `reseed.file`
remains the HTTPS/SU3 option. Settings and the setup wizard read and write
the autostart marker on a worker with generation fencing and reject callbacks
from retired views. In Settings, the read and write workers catch runtime
failures and recover from `CONFIG_IO` executor rejection. A rejected or
failed write re-enables the row, restores the previously displayed value
and reports the localized change failure; a failed read leaves the row
usable and reports the localized read failure. Preserve existing keys and
distinguish live changes, tunnel reloads and restarts.
Router data lives under the app-specific `open-i2pd` directory. Torrent
payload grants are separate from router configuration. See the
[SAF broker reference](torrent/saf-storage.md) for grant and recovery
rules.

Android backup and device transfer rules exclude app data. Display
protection applies to the host window and separately to dialogs.
Mail protects its own screen. Notifications, provider UIs and other
apps remain separate surfaces. Treat logs, identities, paths and
transfer details as sensitive.

## Interface language

English in `values` supplies the source and fallback. The other
catalogs are `values-es`, `values-ru` and `values-zh-rCN`.
`locales_config.xml` declares `en`, `es`, `ru` and `zh-CN`.
Gradle uses the resource qualifier `zh-rCN` for Simplified Chinese.
Keep all catalogs, plurals, positional arguments and metadata aligned.

`AppCompatDelegate.setApplicationLocales` selects the app language.
An empty list follows Android. Format visible numbers with the active
resource locale. Classify technical tokens with `Locale.ROOT`. Keep
addresses, file names, log text and wire values unchanged.

Fastlane store metadata under `android/fastlane/metadata/android/` ships
the same four locales: `en-US`, `es-ES`, `ru-RU` and `zh-CN`. Each has
the invariant `OpenI2Pd` title, a short description and the existing I2P
description translated without adding claims or download links. Keep
those listings aligned with the English source and the in-app catalogs.
Static shortcut short/long labels follow the same four resource catalogs.

## Activity context and night mode

`MainActivity.attachBaseContext` reads the saved night-mode preference
and applies it with `AppCompatDelegate.setDefaultNightMode(...)` before
calling `super.attachBaseContext(base)`. It does not call `getDelegate()`
before AppCompat has attached the activity base context. The per-activity
theme overlays, dynamic color, contrast and motion preferences are applied
in `onCreate` through `UiAppearance.prepare` after the base is attached.
Keep this ordering; static inspection of the pinned dependency does not
replace device validation: verify cold start, each saved theme on API 29
and a current API, rotation, recreation and per-app locale changes.

## Verification by platform

The [4.3.0 Android build and production signer](https://github.com/daviduhden/openi2pd/actions/runs/53074670621)
validated JVM, Lint, API 29 emulator UI/accessibility and protected production
signing on `089cd1795`; see the
[4.3.0 release evidence](releases/4.3.0.md#release-evidence). Use the
[validation matrix](maintainers/continuous-integration.md) to separate build,
emulator, signing and physical-device evidence; device-only migration,
shortcut and theme checks remain pending.

Review `UiContractTest`, `TrafficPresentationTest`, `LiveTrafficHistoryTest`,
`RouterStatusParserTest`, `UiDialogEpochTest`, `UiDialogLifecycleTest`,
`MainActivityConfirmationTest`, `SettingsAppearanceTest`,
`AndroidBrandingResourcesTest` and `LocaleResourceTest` alongside the changed
paths. `AndroidBrandingResourcesTest` is a pure-JVM source contract for the
canonical Android color roles and static shortcut metadata; it does not
validate rendered icons or device behavior. The compile-free
guards `tests/check-android-dialog-authority.cmake` and
`android/tools/check-android-locales.pl` pin autostart worker recovery,
the four-catalog feedback strings, the Fastlane locale inventory,
night-mode attachment ordering and locale parity. Exercise boot,
notification denial, rotation, process death, autostart failure paths,
an expired drain, callback retirement, stale confirmations, real provider
failures, TalkBack and in-place updates on the relevant devices. Record
which cases ran and which remain open.

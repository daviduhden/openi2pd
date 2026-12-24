<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: android java25.

Documents project documentation.

-->

# Java 25 on Android (openi2pd)

Status: toolchain verification and static audit, updated for the current 4.1.0
code line. This document covers the Android build toolchain and Java 25
language/class-file compatibility only. The latest completed default Android
run `51612689906` on `79cf34a95` passed arm64-v8a/x86_64 builds, 294 JVM tests,
Lint, Javadoc/JNI and DEX checks; API 29 UI and signing were skipped there,
with their latest executed evidence in run `51190994599` on `ebc9f39c1`.
Historical 4.0.0 evidence remains in [4.0.0 readiness](release/4.0.0-readiness.md).
These results do not validate unpublished December 2026 changes or
physical-device behavior. The Java 21 API denylist and the metric
`android:labelFor` association are static checks whose manual workflow
coverage follows the Android job.

The Android app is Java source compiled by JDK 25 into class-file version 69,
then converted by D8/R8 into DEX for Android's ART runtime. No OpenJDK is
packaged in the APK and Android does not execute OpenJDK bytecode.

## Modernization policy

Modern Java is an explicit project objective. Prefer records, sealed
interfaces/classes, exhaustive pattern switches, switch expressions, text
blocks, lambdas/method references, functional interfaces, generics,
streams/collectors, `Optional` and modern collection APIs when they make the
model or ownership clearer. This is not a requirement to replace every
procedural helper with a class; abstractions still need a contract and a
testable boundary.

The distinction below is mandatory:

- **Source-language features** are compiled by JDK 25 and transformed by
  D8/R8 into DEX. Records, sealed types, pattern matching, switch expressions,
  text blocks and similar constructs are source-level and do not require a new
  Android bootclasspath API.
- **Library APIs** come from the API 37 `android.jar` and the device runtime.
  `java.util.concurrent` virtual threads, scoped values and structured
  concurrency are not automatically available merely because the source level
  is 25. They remain guarded until a compile probe and device/emulator evidence
  prove the exact API on all supported levels.

No JDK is bundled in the APK and core-library desugaring is not enabled. Do not
lower `sourceCompatibility`/`targetCompatibility` or claim a Java 25 library
feature from a source-language compile alone. Current source-level adopters are
the sealed `RouterCommand` records with exhaustive service dispatch and the
typed `LogLevel` enum used by log filtering. Static and dynamic status is
recorded in `docs/android-modernization.md` and the manual Android CI lane.

## Java command and filter invariants

- `RouterCommand` is a sealed interface whose records stay nested in the same
  file. `RouterService.onStartCommand` uses an exhaustive pattern switch with
  no `default`; a new action requires a record, a `fromAction` mapping, a
  service case and a `RouterCommandTest` update. Null/absent action is
  `Restore`, and unknown actions return `START_NOT_STICKY`.
- `LogLevel` is a typed enum used by `LogFilter`/`LogsFragment`. `ALL` and
  `DEBUG` are unfiltered, while `INFO`/`WARN`/`ERROR` are minimum thresholds,
  so `WARN` includes errors. Native tokens are classified with `Locale.ROOT`;
  the supported set remains `none/critical/error/warn/info/debug`.
- `RouterCommandTest` and `LogFilterTest` are plain JVM tests because the
  command decoder does not import Android classes. They are included in the
  37-suite/294-test JVM run `51612689906` on `79cf34a95`; API 29 device/UI
  behavior remains a separate opt-in lane.

## Toolchain matrix

| Layer | Selected | Evidence |
|---|---|---|
| Gradle launcher JVM | OpenJDK/Temurin **25.0.4.1+1-LTS** | `./gradlew --version` with `JAVA_HOME=/path/to/jdk25`; the wrapper also starts on JDK 27 |
| Gradle | **9.9.4** | wrapper properties pin the distribution and SHA-256; `./gradlew --version` |
| Java compiler toolchain | **exact JDK 25** | `./gradlew javaToolchains` selects Temurin 25 from `JAVA_HOME` |
| Java source level | **25** | `compileDebugJavaWithJavac` task: `source=25` |
| Java target / class-file | **25 / major 69** | task: `target=25`; `javap` reports major 69 |
| Android Gradle Plugin | **9.4.1** | `android/build.gradle` |
| D8/R8 (verification) | AGP 9.4.1-selected; **no repository pin** | the manual Android job resolves the R8 JAR from AGP's classloader and runs the probe at `--min-api 29`; the historical standalone R8 9.4.28 transcript below is provenance only |
| Kotlin | **disabled** (AGP 9.4.1 resolves Kotlin 2.2.10) | module DSL `enableKotlin = false`; the version claim is a resolved-metadata observation, not a bundled JDK/ART fact |
| compileSdk / targetSdk | **37** | unchanged in `android/app/build.gradle` |
| SDK Build Tools | **37.0.0** | Explicit Gradle pin; CI installs it |
| minSdk | **29** | Android 10 minimum; raised from 24 |
| NDK | **30.0.16248370** (overridable) | r30 LTS; C++23 JNI build |
| Device runtime | ART, API 29+ | no JVM/JDK in the APK |
| Core library desugaring | not enabled | not needed for the language features used |

The root build script (`android/build.gradle`) still rejects a Gradle JVM below
25. The Java toolchain is exact 25; the Gradle JVM only has to be 25 or newer.
JDK auto-download remains disabled in `android/gradle.properties`, so JDK 25
must be installed locally.

AGP 9.4 is the current stable line and supports at most API level 37; it
requires Gradle 9.6.0 or newer and defaults to SDK Build Tools 36.0.0. This
tree pins Gradle 9.9.4 and uses the SDK 37 platform, so the supported
combination is explicit. AGP's default NDK is 28.2.13676358, but this project
uses the current r30 LTS (`30.0.16248370`) for its C++23 toolchain; that is a
deliberate override, not an AGP default. AGP 9.5 is a preview and is not used.

The versions in this document are pin-level statements. The published 4.0.0
final-candidate Android lanes are recorded in
[4.0.0 readiness](release/4.0.0-readiness.md) and built the debug and unsigned
release APKs, ran JVM tests, Lint, Javadoc/JNI parity and the API 29 emulator
UI. Later local changes require a fresh CI dispatch.

## Source level, target level and ART

- `sourceCompatibility = JavaVersion.VERSION_25` selects the Java 25 language
  rules (records, sealed types, pattern matching, unnamed patterns, flexible
  constructor bodies, and the other final Java 25 language changes).
- `targetCompatibility = JavaVersion.VERSION_25` makes `javac` emit class-file
  major version 69.
- The Java toolchain compiles with an exact JDK 25 compiler.
- D8/R8 reads class-file 69 and emits DEX. The manual Android job resolves the
  AGP-selected R8 JAR, runs the probe with `--min-api 29` and requires DEX
  **039**, then checks the debug APK's `classes.dex` and rejects surviving
  `java/lang/Record`, `ObjectMethods`, `SwitchBootstraps` or `MatchException`
  references. The older standalone probe below used `--min-api 24` and DEX
  **037**; it is retained as historical provenance only.
- ART executes DEX, not class files. Source/target 25 neither raises `minSdk`
  nor puts a JDK into the APK.
- Language features are a compile-time property. D8/R8 desugars records,
  pattern switches and similar constructs; the application still runs on ART.
- Library APIs are a separate property. D8/R8 does not add `java.*`
  implementations. Those come from Android's API 37 bootclasspath, and
  missing JDK APIs remain missing at runtime.

### Explicit layer limitations

| Layer | Checked fact | Not claimed |
|---|---|---|
| `javac` | The standalone Java 25 probe builds with `--release 25` and reports class-file major 69. AGP is configured for source/target 25 with an exact JDK 25 toolchain, and the manual job asserts major 69 in the compiled debug classes. | Post-tag source edits have not been recompiled locally; CI must rerun the Android job for them. |
| D8/R8 | The manual job runs the AGP-selected D8/R8 probe at `--min-api 29`, requires DEX 039, and checks the APK's lowering. The historical standalone R8 9.4.28 probe used `--min-api 24` and produced DEX 037. | The 4.0.0 candidate results are recorded in release readiness; later changes require a fresh run. Release minification remains disabled, so minified R8 rules are not exercised. |
| ART | ART executes DEX; records/pattern switches are desugared for the configured minSdk (29 in the current build). Java 25-only library APIs are absent from API 37 `android.jar`. | The published 4.0.0 candidate ran the opt-in API 29 emulator UI; no physical-device run proves every Java 25 construct or API on API 29 or current Android. |

These are separate claims. A successful `javac` or synthetic D8/R8 probe does
not imply that the openi2pd APK, minified release or ART runtime is validated.

## Build configuration changes

`android/app/build.gradle`:

- `ndkVersion` is declared on the Android extension (the previous
  `defaultConfig` placement is not a valid AGP 9.4 DSL member), and
  `buildToolsVersion` uses assignment form. Both are asserted by
  `check-config.sh`.
- Release builds request `debugSymbolLevel 'FULL'`; Lint emits text and XML
  reports. The release APK remains unsigned and minification remains disabled.
- `compileOptions` now sets **both** `sourceCompatibility` and
  `targetCompatibility` to `JavaVersion.VERSION_25`. The earlier 17 setting was
  removed.
- The `java { toolchain { languageVersion = JavaLanguageVersion.of(25) } }`
  block is kept, so compilation uses JDK 25 rather than the Gradle JVM.
- Stable pinned dependencies were added for the UI work:
  `androidx.core:core:1.20.0`, `androidx.appcompat:appcompat:1.8.0`,
  `androidx.activity:activity:1.13.1`, `androidx.fragment:fragment:1.9.2`,
  `androidx.lifecycle:lifecycle-viewmodel:2.11.1`,
  `androidx.lifecycle:lifecycle-livedata:2.11.1`,
  `androidx.preference:preference:1.2.1`,
  `androidx.recyclerview:recyclerview:1.4.0`,
  `com.google.zxing:core:3.6.0`,
  `com.google.android.material:material:1.14.0`.
  Unused `constraintlayout`, `swiperefreshlayout` and
  `commons-configuration2` entries were removed; the UI uses plain
  `LinearLayout`/`RecyclerView` views and the line-based `RouterConfigStore`,
  not an INI object model.
- Prepared, not auto-run, test dependencies were added:
  JUnit `4.13.2`, `androidx.test:core:1.7.0`,
  `androidx.test:runner:1.7.0`, `androidx.test:rules:1.7.0`,
  `androidx.test.ext:junit:1.3.0`,
  `androidx.test.espresso:espresso-core:3.7.0`.
  `testInstrumentationRunner` is set. Pure-JVM tests for the status/log
  parsers, state/control presentation, INI value validation and immutable
  model bounds live under `android/app/src/test/`; they are not run
  automatically and their execution is deferred to CI.
- `compileSdk`/`targetSdk` remain 37 and `minSdk` is 29 (Android 10). The NDK pin is
  updated to r30 LTS (`30.0.16248370`) for the current C++23 Clang toolchain;
  the CMake graph remains the same. ABI splits, signing policy, release
  minification and Lint settings were not changed. No JDK is bundled and core
  library desugaring is not enabled.

The Java-only app sets `enableKotlin = false` on its Android extension.
This prevents the plugin from configuring Kotlin compilation for Java 25.
`android/gradle.properties` documents the JDK 25 requirement and keeps
toolchain auto-download disabled.

The Gradle wrapper (`9.9.4` plus SHA-256) and the AGP classpath (`9.4.1`) are
pinned. CI remains manual-only.

The dependency coordinates above were checked against Google Maven and Maven
Central; every POM returned HTTP 200. `:i2pd:dependencies` resolved the
`debugCompileClasspath` without a failure.

## Visual identity resources

The branding pass did not change the Java 25/Gradle toolchain or add a
dependency. It added source resources only:

- adaptive launcher icon (`mipmap-anydpi/ic_launcher.xml`, plus a v33
  `<monochrome>` variant), a 108dp vector foreground generated from
  `assets/branding/symbol.svg`, and `values-v31/themes.xml` for the platform
  Android 12+ splash;
- semantic light/dark palettes in `values/colors.xml` and
  `values-night/colors.xml`, wired into the existing Material 3 theme;
- a full-colour About mark and a single-colour notification/Quick Settings
  mark; the manifest label is now `openi2pd`, the Java namespace is
  `dev.uhden.i2pd.router`, and the release application ID is `dev.uhden.i2pd`.

These are XML resources, not Java APIs. AAPT2 resource linking, APK packaging,
Lint, resource crunching and device rendering were not run here; see the
pending list below.

## Java 25 probe and verifier

`android/tools/java25-probe/check-config.sh` is a compile-free guard for CI. It
verifies Java 25 source/target and toolchain pins, compile/target SDK 37,
minSdk 29, NDK/AGP/Gradle pins, disabled JDK auto-download, the AGP
bundled-Kotlin workaround and the certificates asset target. It also rejects
known JDK-only APIs (`java.lang.foreign`, `java.lang.invoke`,
`java.lang.classfile`, `ScopedValue`, `StableValue`, `java.util.Sequenced`,
`javax.crypto.KDF`, PEM encoder/decoder, virtual-thread/structured-concurrency
APIs and `jdk.incubator.vector`) in app source. The Java 21 collection and
platform additions below are refused by call shape (dot plus opening
parenthesis), and a negative self-test runs on every invocation so a local
identifier such as `reversed` or a helper named `getFirstValue()` is not a
false positive. The script also walks the four metric layouts: the label
`TextView` must be the element immediately before the value, its
`android:labelFor` must name that value, and every `labelFor` must resolve
inside the same layout. It is not a substitute for javac, D8/R8, Lint or
device testing.

The verifier now passes **all** probe classes (nested records included) to
D8/R8 and requires DEX version **039** at `--min-api 29`; the historical
transcript below used one class and DEX 037 and is retained only as
provenance. The manual Android job runs this verifier with AGP's resolved R8
JAR; the published 4.0.0 candidate is recorded in release readiness, and
later changes remain pending a fresh dispatch.

The probe is in `android/tools/java25-probe/`. It is not part of the app and is
not added to the APK. It exercises:

- records (`Started`, `Stopped`);
- a sealed interface (`Event permits Started, Stopped`);
- record deconstruction patterns and an exhaustive pattern switch;
- a guarded pattern switch label (`when at > 0`);
- unnamed patterns (`case Started(var name, _)`);
- flexible constructor bodies with validation statements before `super(...)`.

All features are final in Java 25. No preview flag is used.

The manual CI probe obtains its R8 JAR from the D8 and R8 classes loaded by
AGP's AppPlugin classloader. AGP may bundle them without a separate Maven R8
artifact. From `android/`, run `./gradlew --no-daemon writeJava25R8Classpath`;
read `build/reports/java25/r8-classpath.txt`. Both entry points must originate
from the same existing canonical JAR. Do not substitute a cache or SDK search:
an older standalone tool can reject major 69 after app dexing succeeds.
The report and tool version are retained in CI. The published 4.0.0
final-candidate run passed this probe; post-tag changes require a fresh
dispatch. The earlier module-only resolver failed CE-091.

Exact command:

```sh
JAVA_HOME=/path/to/jdk25 \
R8_JAR=/path/to/r8.jar \
ANDROID_JAR=/path/to/android-sdk/platforms/android-37.0/android.jar \
./android/tools/java25-probe/verify-java25.sh
```

Observed result with JDK 25. The transcript below was recorded before the
Android 10 bump and still shows `--min-api 24`; it is historical evidence and
must be rerun at `--min-api 29` before being treated as current validation.

```text
javac: javac 25.0.4.1
java:  openjdk version "25.0.4.1" 2026-08-18 LTS

== javac --release 25 ==
Java25Probe.class major version: 69

== run on the build JDK (not ART) ==
[started router, started router, stopped shutdown]
validated=25

== D8 --min-api 24 ==
.../dex/classes.dex  7528 bytes

== R8 --min-api 24 ==
.../r8/classes.dex   6880 bytes

== DEX magic ==
   d   e   x  \n   0   3   7  \0
   d   e   x  \n   0   3   7  \0
```

The same verifier was run with the host JDK 27 as the build JDK (`javac 27`,
`--release 25`). It also produced major 69, D8/R8 `classes.dex` files of 7528
and 6880 bytes, and DEX magic `dex\n037\0`. This is historical evidence that
one standalone R8 9.4.28 invocation accepted class-file 69 at `--min-api 24`.
It does not identify the D8/R8 artifact AGP 9.4.1 uses for the app, nor prove
current `minSdk 29` DEX generation.

The probe was also used in a **synthetic** Android project outside the
repository (package `dev.uhden.i2pd.java25probe`, no native code, no
AndroidX) with Gradle 9.8.1, AGP 9.4.1 and the JDK 25 toolchain:

```sh
JAVA_HOME=/path/to/jdk25 \
ANDROID_HOME=/path/to/android-sdk \
./android/gradlew -p /path/to/agp-probe :app:assembleDebug
```

That synthetic build was `BUILD SUCCESSFUL`. The APK reports
`minSdkVersion:'24'`, `targetSdkVersion:'37'`, `compileSdkVersion='37'`; its
class files are major 69; its historical probe DEX files were version 037;
and dexdump showed D8-generated synthetic record and type-switch classes. This
is evidence for that external synthetic probe, **not** for the openi2pd app
APK or the current AGP-resolved D8/R8.

## AGP 9.4.1 / Gradle 9.8.1 / JDK 25 investigation (historical)

With `compileOptions` at 25 and AGP's built-in Kotlin enabled, even the task
graph fails before compilation:

```text
Execution failed for task ':i2pd:tasks' (registered by plugin 'org.gradle.help-tasks').
> Could not create task ':i2pd:compileDebugKotlin'.
   > Unknown Kotlin JVM target: 25,
     available targets are 1.8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24
```

AGP 9.4.1 resolves Kotlin 2.2.10, whose highest JVM target is 24. It creates a
Kotlin compile task even for a Java-only app and derives its target from the
Java target. The historical check succeeded with the project-wide option
`android.builtInKotlin=false`:

```sh
JAVA_HOME=/path/to/jdk25 ANDROID_HOME=/path/to/android-sdk \
  ./gradlew :i2pd:tasks
# BUILD SUCCESSFUL
```

AGP deprecated the project-wide option. The pinned 9.4.1 API exposes
`CommonExtension.enableKotlin` for individual modules. The app now uses
that setting as recommended in the [Android Gradle plugin roadmap](https://developer.android.com/build/releases/gradle-plugin-roadmap).
The task-graph result above predates the migration.

AGP accepts the Java 25 source/target. A temporary init script printed the
resolved compile task configuration:

```text
COMPILE_OPTIONS source=25 target=25 release=null args=[-XDstringConcat=inline]
BOOTSTRAP=null
CLASSPATH_HAS_ANDROID=true
```

`./gradlew javaToolchains` selected `Eclipse Temurin JDK 25 (25.0.4.1+1-LTS)`
at `/path/to/jdk25`.

An earlier revision of the app's Java compiled after the UI/architecture
source and resource identifiers were integrated:

```sh
JAVA_HOME=/path/to/jdk25 ANDROID_HOME=/path/to/android-sdk \
  ./gradlew :i2pd:compileDebugJavaWithJavac
# BUILD SUCCESSFUL
```

The earlier failure was source/resource integration (missing `BuildConfig`,
removed activity/menu IDs and non-constant `R.id.*` switch labels), not an
invalid Java release. Subsequent review edits (foreground-service type,
lifecycle fixes, asynchronous settings loading and the added tests) were not
compiled locally; CI must re-run `compileDebugJavaWithJavac`.
`assembleDebug`, resource linking, Lint and device tests were not completed
before the user froze local builds; CI owns them.

## Java 25 APIs unavailable on Android

These were checked directly against the supplied API 37 `android.jar`; each
class is absent:

| API | JDK status | API 37 android.jar |
|---|---|---|
| `java.lang.ScopedValue` | final in 25 | absent |
| `java.lang.StableValue` | preview in 25 | absent |
| `javax.crypto.KDF` | final in 25 | absent |
| `java.security.PEMEncoder` / `PEMDecoder` | final in 25 | absent |
| `java.lang.classfile` (Class-File API) | final in 24 | absent |
| `java.util.concurrent.StructuredTaskScope` | preview in 25 | absent |
| `java.lang.foreign` (FFM) | final in 22 | absent |
| `jdk.incubator.vector` (Vector API) | incubator in 25 | absent |

`java.lang.Record` is present in the compileSdk `android.jar`, so a record
compiles. It does **not** exist in ART 10/API 29: D8 must remove the record
superclass and `ObjectMethods` bootstrap, and `Class.isRecord()` /
`getRecordComponents()` (API 33) remain unavailable. A record can therefore be
used as a value type but not reflectively. The same applies to the sealed
`RouterCommand` pattern switch: javac emits
`java.lang.runtime.SwitchBootstraps.typeSwitch` and may reference
`java.lang.MatchException`; D8 must lower both for API 29. These are **D8
bytecode desugaring** requirements, separate from core-library desugaring.

| API family | Available on API 29 | App rule / replacement |
|---|---|---|
| `List.of`/`Map.of`/`Set.of`, `*.copyOf` | no (API 30–31) | use `Collections.unmodifiable*` over a fresh collection |
| `String.repeat/isBlank/strip/lines/formatted` | no (API 33) | explicit loops/`trim`/`replace` |
| `String.stripIndent` | no (API 33) | strip each line explicitly; `stripIndent` is an instance method, not a `String.` static form |
| `List.getFirst/getLast/addFirst/addLast/removeFirst/removeLast/reversed` | no (API 35, `SequencedCollection`) | indexed access; on an existing `Deque` use `peekFirst`/`pollFirst`/`offerFirst`, which do exist on API 29 |
| `Stream.toList`, `Optional.isEmpty`, `HexFormat` | no (API 33–34) | collectors/`isPresent`, manual hex |
| `Math.clamp` | no (API 36) | `Math.max(min, Math.min(max, value))` |
| `Thread.threadId` | no (API 36) | `Thread.getId()` (deprecated but present) or a locally assigned id |
| `java.util.concurrent.Flow` | no (API 30) | explicit callbacks/executors |
| virtual threads, `StructuredTaskScope`, `ScopedValue`, `StableValue` | never | platform threads, executors, atomics |
| `Class.isRecord/getRecordComponents/isSealed`, `MatchException` | no | avoid reflection on these; D8 lowers the switch |
| `java.lang.classfile`, FFM, PEM/KDF | never | none; keep out of app code |

The Android level in the availability column is the release that introduced
the method, not a promise that the API 37 `android.jar` in this tree exposes it
at that level; the table is a static policy and the exact floor still needs a
device or `android.jar` check. In every case the reason is the same: D8/R8
desugars language constructs and record/switch bootstraps, it does not
translate a `java.*` library call, and core library desugaring is disabled.
The JDK 25 compile classpath makes the call compile, so only the static
denylist and a future bytecode/API scan keep it out of the APK. A `List`
receiver is the hazard: `ArrayDeque`, `LinkedList` and `Deque` first/last
helpers predate API 29, but a variable typed as `List`/`Collection` cannot
call them there, so the guard refuses the whole call shape and names the
`peekFirst`-style alternatives above. The scan matches call syntax only: a
method reference such as `List::getFirst` has no parenthesis and remains a
review item, not a provable pass.

Core library desugaring remains disabled: it would not add any of these
platform APIs. The Gradle compile classpath still contains the JDK 25 platform
classes, so a JDK-only API can compile and fail on ART; the static
`check-config.sh` denylist and a bytecode/API scan are the guards.

Avoid all JDK-only APIs in app code. Note that the Gradle compile classpath
contains both `android.jar` and the JDK 25 platform classes (`BOOTSTRAP=null`,
`android.jar` on the classpath). `javac` may therefore resolve a JDK 25 API
that will be missing on ART. Source review and a bytecode/API scan are needed;
Android Lint alone is not a complete check for JDK-only APIs.

## Metric label association

Metric rows in `fragment_dashboard`, `fragment_statistics`,
`fragment_tunnels` and `fragment_network` pair a label `TextView` with a value
`TextView`. The label carries `android:labelFor="@id/<value>"` so a screen
reader announces the unit with the number; no layout structure, dimension or
theme value changed. `check-config.sh` enforces the pairing statically, and
`UiContractTest.metricLabelsAreAssociatedWithValueViews` repeats it on an
inflated layout in the manual device lane. `stat_chart_peak` deliberately has
no `labelFor`: the preceding text is the chart-window description, not a label
for the peak value, and pointing it at the peak would misstate the semantics.
Readers treat `labelFor` on a non-editable value inconsistently, so the
association is a static contract here, not proof of a TalkBack utterance; the
device-lane test asserts the platform getter only. A content-description
fallback was not added because it would duplicate text for readers that do
honour `labelFor`.

## Remaining dynamic validation

The published 4.0.0 final-candidate Android run (see
[4.0.0 readiness](release/4.0.0-readiness.md)) covered arm64-v8a/x86_64 debug
and unsigned-release APK builds, JVM unit tests, debug/release Lint,
class-file-69/DEX-039 lowering checks, Javadoc/JNI parity and the opt-in API 29
emulator UI. The following remain open for later revisions or physical devices:

- Rerun the Android lanes (`assembleDebug`, `assembleRelease`, JVM tests, Lint,
  Javadoc/JNI parity, probes and APK assertions) for post-tag changes.
- Device: launcher mask/crop, Android 12+ splash in light/dark, themed icon,
  notification small icon, Quick Settings tint and the About mark on API 29 and
  current API levels; TalkBack and font scaling.
- Device/service: FGS lifecycle, process death, rotation, boot/autostart,
  permission flows, SAF provider faults, broker death/rebind, revocation and
  negative seccomp checks.
- JNI runtime: UTF-8-to-UTF-16 conversion with embedded NUL, supplementary
  characters, malformed sequences and a bounded large log snapshot; native
  startup/restart on a physical device.
- Bytecode/API scan for unavailable JDK APIs beyond the current source
  denylist and Lint receiver checks.
- Minified release R8 rules are not exercised while release minification stays
  disabled.

## IPC/JNI boundary status (static)

JNI inbound strings are no longer read through modified UTF-8 `c_str()`: they are
decoded from Java UTF-16 to ordinary UTF-8, and embedded NUL/unpaired surrogates
are rejected before address-book or data-directory use. Native start diagnostics
are bounded to 512 bytes with control bytes flattened. The SAF Binder broker and
router/UI still share the application UID; no UID/process isolation claim is made.
The manual Android CI lane runs `assembleDebug`, `assembleRelease`, Lint for
both build types, both 64-bit ABI JNI/NDK links, JVM tests, the class-file
assertion, Javadoc/JNI parity and the opt-in API 29 emulator lane. The
published 4.0.0 final candidate is recorded in release readiness; post-tag
changes and physical-device checks remain pending manual CI/device validation.

## See also

- [android modernization](android-modernization.md)
- [android jni status](android-jni-status.md)

### Instance API guard coverage

App and instrumentation source guards match instance String calls rather than
only class-qualified spellings. The JNI metadata fixture uses a local
StringBuilder repetition helper for the API-29 lane;
[String.repeat](https://developer.android.com/reference/java/lang/String#repeat(int))
was added in API 33. Positive/negative source fixtures pin literal, variable
and compound receivers while allowing unqualified local helpers. Ambiguous
method names such as BufferedReader.lines and unrelated transform methods
remain for receiver-aware Android Lint. JVM-only tests still run on the build
JDK. This source check supplies no DEX/device execution evidence.

## Per-app locale presentation continuation

UiText maps the closed router/torrent status and safe diagnostic vocabularies
at the Android presentation boundary. Snapshots, command operands, names,
comments, URLs and unknown diagnostics retain their original values. The four
resource catalogs include matching status/error strings and positional file
progress templates; percentage formatting uses the active per-app locale.
TorrentRow receives those display values rather than rendering wire tokens.
UTF-16 caps retain surrogate pairs for TextView and TalkBack.

The settings summary canonicalizes regional and script variants of supported
locales. An empty AppCompat selection remains System; unsupported languages or
Chinese scripts fall back to English. Explicit Hans is Simplified regardless
of region, while Hant never resolves to Simplified.

Service and Quick Settings resource lookups use
[ContextCompat.getContextForLanguage](https://developer.android.com/reference/androidx/core/content/ContextCompat#getContextForLanguage(android.content.Context))
from the existing pinned AndroidX core. This avoids relying on an Activity's
context on API 29-32. Notification publication observes locale identity as
well as router state, and refreshes channel names without replacing user
importance settings. JVM and instrumentation regressions cover resource
fallback, plural templates and supplementary characters; the historical
`79cf34a95` Android run `51612689906` passed the 294-test JVM suite, Lint and
D8/Lint checks, while December 2026 edits and API 29/device refresh remain
pending fresh manual CI.

## Emulator dependency triplet and API floor

Android's x86_64 ABI uses vcpkg's `x64-android` triplet. The application ABI,
Gradle filter and emulator architecture stay `x86_64`; only vcpkg identifiers
and their installed prefixes use `x64`. Both in-tree overlay triplets include
the pinned upstream file before setting API 29 and release dependency mode.
This ordering matters because the upstream x64 triplet selects API 28 and
would override an outer cache hint. The workflow guard and negative fixtures
pin this distinction. Historical `79cf34a95` runs validated native/JVM/Lint
build paths; December 2026 changes and API 29 device rebuilds remain pending
fresh manual CI.

### Activity confirmation ownership continuation

MainActivity confirmations now use a separate UiConfirmationAuthority rather
than borrowing Fragment view tokens. Opaque foreground/session tickets are
retired on replacement, dismissal, stop, destruction and service transitions.
Consumption is one-shot, precedes the action, and rechecks current command
admission; reentrant framework cleanup cannot register or reopen authority.
Permission and autostart state remain independent. The helper uses ordinary
Java library facilities available at minSdk 29; no unavailable JDK 25 runtime
API or Kotlin dependency is introduced. Historical `79cf34a95` JVM/Lint runs
passed; the December 2026 tree changes and API 29/device controls remain
pending fresh manual CI.

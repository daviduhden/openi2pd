<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Java toolchain and Android runtime compatibility.
-->

# Java 25 on Android

The build uses JDK 25 to compile Java source to class-file major 69.
Android Gradle Plugin (AGP) converts the classes to DEX. Devices execute
DEX on ART. The APK contains the native router and the Android app.
The build JDK stays on the build host.

Start with the [Android build guide](devs/building/android.md) for
dependencies, commands and ABI selection. This page explains which
features the app can use and what each verification stage establishes.

## Toolchain matrix

| Layer | Project selection | Source of truth |
|---|---|---|
| Gradle runtime | JDK 25 or newer | `android/build.gradle` rejects older runtimes |
| Java compiler and Javadoc | JDK 25, source and target 25 | `android/app/build.gradle` requests an exact toolchain. `android/gradle.properties` disables toolchain downloads. |
| Gradle | 9.9.4 | `android/gradle/wrapper/gradle-wrapper.properties` pins the distribution and SHA-256 |
| AGP | 9.4.1 | `android/build.gradle` |
| D8 and R8 | AGP's selected distribution | `writeJava25R8Classpath` resolves the loaded D8 and R8 classes and checks that they come from the same container |
| Android SDK | Compile and target 37, minimum 29, Build Tools 37.0.0 | `android/app/build.gradle` |
| Native toolchain | CMake 4.1.2, NDK 30.0.16248370 by default, C++23, `c++_shared` | Gradle's external native build and `android/app/src/main/cpp/CMakeLists.txt` |
| UI | AndroidX and Material Components for Android 1.14.0, Views | The application module disables Kotlin compilation |
| Folding screens | AndroidX WindowManager 1.5.1, Java adapter and matching test library | Device tests publish posture changes. The test library stays out of the APK. |
| Runtime | ART on Android 10 or later | Every executable path must support API 29 or guard a newer call |

The Android ABIs are `arm64-v8a` and `x86_64`. Their vcpkg triplets
are `arm64-android` and `x64-android`. The overlay triplets set API 29
and release dependency mode after including the upstream definitions.
Use a separate native dependency prefix for each ABI. The
[production signer](android-release-signing.md) selects the arm64 split.

## Modernization policy

**Source-language features** and **library APIs** have different
compatibility requirements. Prefer records, sealed types, pattern
switches, text blocks, lambdas and typed generic interfaces where they
clarify ownership or make a case exhaustive. Their compiled bytecode
must pass through the Android toolchain and run on the oldest supported
ART. A call to a library method also needs an implementation on that
device. The project keeps core library desugaring disabled.

- Use records for immutable values. Copy mutable inputs at construction.
  A record holding a list still needs a defensive copy.
- Use sealed types and exhaustive switches for closed command sets.
  Branch on resource IDs using comparisons because AGP can generate
  nonconstant IDs.
- Keep Android services, UI state and JNI handles out of plain value
  types. Keep thread ownership explicit through executors and callbacks.
- Review both app and instrumentation sources against API 29. A host JVM
  unit test can use a newer JDK library without exercising that call on
  a device.

### Commands and filters

`RouterCommand` declares nested records. Add the record, `fromAction`
mapping, exhaustive `RouterService.onStartCommand` case and
`RouterCommandTest` coverage together. An absent action decodes to
`Restore`. An unknown action produces `START_NOT_STICKY`. The service
validates a requested runtime log level before entering native code.

`LogLevel` and `LogFilter` use `Locale.ROOT` for protocol tokens.
`ALL` and `DEBUG` keep all entries. `INFO`, `WARN` and `ERROR` set
minimum severities, so the warning filter also shows errors.
`LogFilterTest` covers the host-side policy. Android resources supply
the translated labels. Keep query text and native log data unchanged.

## API 29 compatibility

Review these common failure modes when adding code to
`app/src/main/java` or `app/src/androidTest/java`.

| Code under review | Compatible project approach |
|---|---|
| `List.of`, `Map.of`, `Set.of`, `copyOf`, `Stream.toList` | Copy into a fresh collection and expose an unmodifiable view as appropriate. Use supported collectors or a loop. |
| `List.getFirst`, `getLast`, `removeFirst`, `reversed` and other sequenced collections | Check bounds and use indexed list access. For a deque, use `peekFirst`, `pollFirst` or `offerFirst` as appropriate. |
| `String.repeat`, `isBlank`, `strip`, `stripIndent`, `formatted` | Keep whitespace and Unicode semantics explicit. Use a bounded loop or a positional resource template. |
| `Optional.isEmpty`, `HexFormat`, `Math.clamp`, `Thread.threadId` | Use `isPresent`, existing bounded codecs, explicit range checks and local identifiers. |
| Virtual threads, structured concurrency, scoped values or `Flow` | Use the existing bounded executor, thread and callback contracts. |
| Record and sealed-type reflection | Use the value's accessors and exhaustive dispatch. Avoid runtime dependencies on record metadata. |
| Class-File API, foreign memory, Vector API, JDK PEM or KDF classes | Keep build-host facilities outside the app. Review an Android-specific implementation and its device coverage before introducing a dependency. |

`android/tools/java25-probe/check-config.sh` rejects selected API names,
instance calls and method references. It checks source spelling and
can reject a call even when the particular receiver would support it.
It cannot resolve every receiver or detect every generated call. Review
new dependencies, generated bytecode and minimum-API behavior separately.
A successful host compilation alone leaves all three questions open.

## Verification stages

The [Android workflow](https://github.com/daviduhden/openi2pd/blob/main/.github/workflows/build-android.yml)
records distinct results. Follow [supervisor review](maintainers/continuous-integration.md)
before scheduling a campaign.

1. **Source review.** The configuration guard checks the toolchain,
   packaged assets, API restrictions, traffic observer ownership and
   metric labels. The locale check covers the four catalogs and
   positional placeholders. The JNI declaration check compares the
   Java and native interfaces.
2. **Compiler and JVM.** The debug build compiles app classes with
   JDK 25. The workflow inspects `RouterService.class` for major 69,
   checks the JVM test reports and compares generated JNI headers
   with the checked-in ABI. JVM results cover the host-side cases.
3. **Javadoc and Lint.** `:i2pd:sourceJavadoc` uses compiled debug
   classes and the Android boot classpath. Doclint includes private
   members, exempts missing comments and treats warnings as errors.
   Put protocol examples in `{@code ...}`. Check references and avoid
   unregistered JDK-internal tags. Review debug and release Lint
   independently.
4. **DEX probe.** `android/tools/java25-probe/verify-java25.sh` builds
   the small source probe with `--release 25`, inspects major 69 and
   runs it on the build JDK. With both `ANDROID_JAR` and `R8_JAR` it
   also processes the outer and nested classes with D8 and R8 at
   `--min-api 29`, checking DEX 039. Omitting both jars skips dexing.
   Providing only one is an error.
5. **Application packaging.** Inspect every DEX entry in the debug,
   unsigned release, universal and instrumentation APKs. The workflow
   expects DEX 039 and checks that unsupported record and pattern-switch
   dependencies such as `ObjectMethods`, `SwitchBootstraps`,
   `java/lang/Record` and `MatchException` have been lowered. Verify
   the native libraries, JNI exports and resources in the relevant
   splits. Release minification remains off. The standalone R8 probe
   gives no evidence about shrinking a production APK.
6. **ART.** Record the instrumentation cases actually executed by the
   optional API 29 x86_64 emulator job. Check physical arm64 devices,
   newer target-SDK behavior, storage providers and upgrades separately.
   Preserve the last completed stage and any skipped dependents when
   a job stops early.

The [4.2.0 release record](releases/4.2.0.md#release-evidence) identifies
the published revision and its jobs. Later changes require their own
evidence. See [Android architecture](android-modernization.md) for
view lifetimes and [JNI contracts](android-jni-status.md) for native
verification.

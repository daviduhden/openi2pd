<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

-->

# Building the Android app

Build the Android app from the repository root. The `android/` project
uses the same C++ sources as the desktop router.

## Requirements

- OpenJDK 25 (Gradle JVM may be newer; the Java toolchain is exact 25)
- Gradle 9.9.4 and AGP 9.4.1 (the wrapper is pinned)
- Android SDK platform 37, Build Tools 37.0.0 (explicit pin), CMake 4.1.2
  (pinned in Gradle) and NDK r30 LTS (`30.0.16248370` or newer)
- Boost, OpenSSL/LibreSSL, zlib and MiniUPnPc 2.2.6+ built for the selected
  Android ABI with the **c++_shared** STL, findable by CMake (for example a
  vcpkg prefix). MiniUPnPc backs the default-on UPnP client and is listed in
  `contrib/ci/android/vcpkg.json`. The Gradle build passes
  `-DANDROID_STL=c++_shared`; do not mix it with the AGP c++_static default.
- No network download happens during the CMake build itself

## Build

Static toolchain guard (no compile, Gradle or D8/R8 run):

```sh
sh android/tools/java25-probe/check-config.sh
```

```sh
export JAVA_HOME=/path/to/openjdk-25
export ANDROID_HOME=/path/to/android-sdk
export ANDROID_NDK_HOME=$ANDROID_HOME/ndk/30.0.16248370
cd android
./gradlew assembleDebug \
  -Pi2pd.ndkVersion=30.0.16248370 \
  -Pi2pd.abis=arm64-v8a \
  -Pi2pd.cmakeArgs="-DCMAKE_PREFIX_PATH=/path/to/dependencies/arm64-android"
```

`arm64-v8a` remains the local default. To reproduce the manual CI split
selection, first prepare both API 29 dependency prefixes. With the same
environment and working directory as above, use

```sh
./gradlew :i2pd:assembleDebug :i2pd:assembleRelease :i2pd:lintDebug :i2pd:lintRelease \
  -Pi2pd.abis=arm64-v8a,x86_64 \
  -Pi2pd.cmakeArgs="-DI2PD_ANDROID_ARM64_PREFIX=/path/to/arm64-android -DI2PD_ANDROID_X64_PREFIX=/path/to/x64-android"
```

The wrapper selects exactly one of these prefixes per native build.
Use absolute paths without spaces. The optional API 29 emulator uses
`-Pi2pd.abis=x86_64` with its own `x64-android` dependency prefix.
Only the arm64 release split is eligible for production signing.

APKs are produced in `android/app/build/outputs/apk/`. The wrapper CMake file
allows package/header discovery outside the NDK sysroot (`BOTH` modes), so the
same `CMAKE_PREFIX_PATH` works locally and in manual CI. The Gradle build invokes
CMake through `app/src/main/cpp/CMakeLists.txt`, which enables
`I2PD_BUILD_JNI`, enables torrents and UPnP, and disables the host daemon, tools, TUI, tests and standalone libraries. Java
source/target 25 is intentional: it compiles to class-file major 69, which
D8/R8 converts to DEX for ART. It does not bundle a JDK and does not make
JDK-only APIs available on Android; see
[Java 25 on Android](../../android-java25.md). Do not lower the Java level to
17 to work around the AGP 9.4.1 bundled-Kotlin target limit. The Java-only
app disables Kotlin compilation in its Android DSL with `enableKotlin = false`.

Development builds enable both optional client screens. Append
`-Pi2pd.mail=false` or `-Pi2pd.irc=false` to a Gradle invocation to
disable one or both. The only other accepted value is `true`.
Disabling IRC also disables its private service and sets
`I2PD_BUILD_IRC=OFF` in the native graph. These options control
feature availability. Java sources and resources for disabled screens
can remain in an APK. Enabling a client never opens a connection on
installation. The full-client build packages `libopeni2pd_irc.so`
separately from `libi2pd.so` and uses the same `libc++_shared.so`.

For a vcpkg-based dependency prefix, use the corresponding
`$VCPKG_ROOT/installed/<triplet>` path as `CMAKE_PREFIX_PATH`.

The Android JNI graph is documented in
[Android JNI status](../../android-jni-status.md), and the Java 25/D8/R8/ART
limitations are in [Java 25 on Android](../../android-java25.md).

## What changed from upstream i2pd-android

- `ndk-build`/`Android.mk` replaced by CMake. GNU make is not used.
- C++23 sources; NDK r30 LTS+ is required.
- The WebView administrative console and `[http]` options were removed.
- Immutable native status snapshot added through JNI
  (`getStatusSnapshot`/`getRecentLogs`; the older `getStatusSummary` remains a
  compatibility helper). See [Android JNI status](../../android-jni-status.md).
- App-specific external storage replaced broad `MANAGE_EXTERNAL_STORAGE`
  permissions.
- Hard-coded release signing credentials removed.
- Cleartext WebView traffic removed.
- The launcher no longer shows storage-permission gate activities.
- UPnP is enabled by default. The JNI target links MiniUPnPc, the manifest
  declares `ACCESS_LOCAL_NETWORK` for Android 17+, and the service holds a
  Wi-Fi multicast lock while the router runs. Denying the runtime permission
  leaves I2P connectivity available but disables UPnP port mapping.

## Checking a particular revision

The [4.2.0 release record](../../releases/4.2.0.md#release-evidence)
applies to the tagged sources. For later changes, check the exact SHA,
dependency prefixes and selected ABIs. Include
`:i2pd:assembleDebug`, `:i2pd:testDebugUnitTest`, `:i2pd:lintDebug`,
`:i2pd:lintRelease` and the JNI/NDK link with OpenJDK 25 for each subsequent
revision. Device/FGS/rotation/boot/SAF-provider tests remain manual. The
Android router and UI processes share an app UID. See the
[process and UI boundaries](../../android-modernization.md).

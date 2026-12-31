<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: Android project entry point.
-->

# openi2pd Android app

For installation, permissions and daily use, start with the
[Android user guide](../docs/user-guide/android.md). It distinguishes
the signed 4.2.0 APK from development builds.

## Build from this checkout

The [Android build guide](../docs/devs/building/android.md) covers the
SDK, native dependencies, ABI selection and Gradle commands. The
`:i2pd` module lives in [app](app). Its
[CMake entry point](app/src/main/cpp/CMakeLists.txt) builds the C++23
router from the parent source tree. There is no separate router checkout
or submodule.

Use the [Java 25 toolchain matrix](../docs/android-java25.md#toolchain-matrix)
when preparing the build host. Android runs the resulting DEX on ART.
The app uses native Material 3 Expressive Views and static launcher
shortcuts; it has no home-screen app widget. The [adaptive shell](../docs/android-modernization.md#navigation-and-presentation)
uses the Java adapter for Jetpack WindowManager. APK outputs go under
`app/build/outputs/apk/`. The production signer accepts only the
`arm64-v8a` release split. The `x86_64` target supports emulator coverage.

## Find the implementation

| Area | Start here |
|---|---|
| UI, service lifetime, foreground policy and accessibility | [Android architecture](../docs/android-modernization.md) |
| Java, AIDL and native status, control and log data | [JNI and Binder contracts](../docs/android-jni-status.md) |
| Source compatibility, API 29 and locale checks | [Java 25 on Android](../docs/android-java25.md) |
| Torrent documents, grants and provider failures | [Storage Access Framework](../docs/torrent/saf-storage.md) |
| Signing, artifact identity and recovery | [Android release signing](../docs/android-release-signing.md) |

Keep the application ID `dev.uhden.i2pd` separate from the Java,
AIDL and JNI namespace `dev.uhden.i2pd.router`. Rebuild the app and
native libraries together when changing a Binder descriptor or JNI
signature. Older packages with different IDs keep separate app data.
See [installing and updating](../docs/user-guide/android/setup.md#install-or-update).

## Review a change

Follow the [manual Android workflow](../.github/workflows/build-android.yml)
from source checks through unit tests, Lint, JNI verification and APK
assembly. Distinguish an instrumentation APK build from tests executed on
a device. The optional emulator job and the protected release signing job
have separate prerequisites. Record the revision, ABI, Android API level
and stages actually completed. Use synthetic data for UI and storage
fixtures. Keep credentials, router identities and provider documents
out of artifacts.

## License

See the [BSD-3-Clause license](../LICENSE). Preserve the source headers
and license notices from the upstream PurpleI2P/i2pd-android project.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: Android security.

Documents Android platform isolation.

-->

# Android security and isolation

Android uses the Android application sandbox, Java 25 Material 3
Expressive Views and native C++23 JNI with `minSdk 29`. The router,
activity and torrent storage may share the application UID; the UI is not
an independent security boundary from the router service. The optional
SU3 verifier can run in a declared isolated process, and components use
minimal permissions, explicit non-exported declarations where applicable,
Binder/AIDL checks, app-private storage, SAF grants and provider
revocation handling. Mail and IRC credentials remain ephemeral in
app-private memory rather than ordinary logs or backups; no Android
Keystore credential-store adapter is wired, so the shared capability
matrix reports credential protection as `BLOCKED_BY_PLATFORM`.

## Manifest and platform policy

The Android **About → Security status** card is read-only and reports
build debuggable state, backup/data-transfer exclusion (validated from
both `cloud-backup` and `device-transfer` sections of
`data_extraction_rules.xml`), platform cleartext blocking (both
`NetworkSecurityPolicy` and `network_security_config.xml` base/exception
checks), exported-component exposure (launcher plus only
signature/signature-or-system-based entries; the privileged flag never
upgrades a normal or dangerous permission), separate
`:router`/`:torrent_storage` processes and isolated SU3/IRC helpers,
screenshot protection and the memory-only credential/app-storage boundary
without exposing key material.

The manifest disables cleartext traffic through `network_security_config.xml`
(system trust anchors only), excludes all cloud/device-transfer backup
roots, sets `extractNativeLibs="false"`, marks the foreground
notification private without timestamps, and keeps PendingIntents
explicit and immutable.

## Limits and validation

The card reports installed-manifest and platform-policy declarations; it
does not query the result of native seccomp/no-new-privs or isolated
service startup. Manifest isolation settings, Keystore/hardware-backed
availability, isolated service behavior, JNI lifetimes, SAF provider
failures, rotation, process death, TalkBack, API 29 and current device
flows require manual Android CI and physical-device validation. Source
inspection alone does not establish device evidence. The UI and router
share app data and the `INTERNET` permission, so this is not a complete
multi-tenant or untrusted-app sandbox. See
[`docs/android-modernization.md`](../../android-modernization.md),
[`docs/torrent/saf-storage.md`](../../torrent/saf-storage.md) and
[process capabilities](../process-capabilities.md#android).

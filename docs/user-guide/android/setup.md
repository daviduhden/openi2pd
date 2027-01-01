<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Install, update and first start

The signed APK needs Android 10 (API 29) or later and support for
`arm64-v8a` apps. Check your device specifications if you are unsure. The
release includes the router; you need no separate Java installation.

## Check the download

1. Open the project's releases page and choose the signed APK for your
   device together with the `SHA256SUMS` and `SHA512SUMS` files from the
   **same release**. Use the exact filename shown there. Development APKs
   from a build job can have a different signer or processor target.
2. Use a trusted checksum tool to compare the downloaded APK with the entry
   for its exact filename in both lists. A mismatch means you should stop
   and obtain a fresh copy from a trusted source.
3. Check the package ID `dev.uhden.i2pd` and the signing certificate. The
   release notes publish the expected certificate fingerprint. The file
   checksum identifies this particular APK and changes between versions;
   compare the signer with an independently trusted copy when available.

If you have the Android SDK Build Tools on a computer, the following command
verifies the signature and prints the signer information. Replace
`openi2pd-VERSION-android-arm64-v8a.apk` with the exact file you downloaded
and compare the **certificate SHA-256 digest** with the trusted fingerprint
for that release.

```sh
apksigner verify --verbose --print-certs openi2pd-VERSION-android-arm64-v8a.apk
```

## Install or update

For an update, first [preserve your data](recovery.md#before-an-update-or-device-change).
Pause transfers, choose **Graceful stop** and wait for **Stopped**, then
install over the existing package to keep its app data.

Open the verified APK on the device. If Android asks for permission to
install apps from this source, grant it only to the app you used to open
the file. Remove that permission after installation.

If the update fails, keep the installed version and its data. Check the
processor, Android version, package ID, signer and version code. The 4.3.1
candidate targets version code `4030103` (base `4030100`) for the
`arm64-v8a` split; the latest published 4.3.0 release uses `4030003` and
the earlier 4.2.0 release used `4020003`. Older apps
with IDs `org.openi2pd.router` or `org.purplei2p.i2pd` have their own
storage; installing OpenI2Pd leaves that data in the old app and does not
import it. Avoid running two routers on the same local ports.

## First start

New installations show **Set up OpenI2Pd**. An update can go straight to the
router screen. Review the optional permissions before continuing.

| Choice | What it changes | If you decline |
|---|---|---|
| Notifications | On Android 13 and later, allows the foreground status and stop controls to appear in notifications. | Open **Home** to check the running state. You can revisit **More → Management → Settings → Notifications**. |
| Local network access | On Android 17 and later, lets UPnP contact the local gateway for port mapping. | Automatic gateway mapping is unavailable. The router can still connect to I2P. |
| Start at boot | Asks Android to restore a previously requested run after reboot. | Open the app and start the router when needed. An explicit stop remains in effect either way. |
| Review battery optimization | Opens the system controls for background limits. | Android or the device vendor may interrupt long-running tunnels and transfers. |

Select **Open dashboard** to finish the wizard. Android may still ask about
missing permissions if you skipped a step. After those prompts close, a
fresh installation can start automatically. If you see **Stopped**, select
**Start**. Allow time for initial peer discovery and tunnel construction.
Look for changing peer counts and inbound and outbound tunnels before using
a client.

## Background use and battery

The router uses an Android foreground service with a persistent
notification. It can keep routing when you switch apps or remove the
activity from the recent apps list. If notifications are disabled, the
router can still run, but its foreground status and stop controls may not be
visible in the notification shade.

Continuous transfers, floodfill participation and transit tunnels can use
battery and mobile data. Review the bandwidth and transit settings if those
costs matter. A transit limit alone does not cap all device traffic.

If you need persistent connections, review **Battery Optimizations** in the
app menu or the setup step and any manufacturer-specific restrictions. An
exemption can increase power use and cannot guarantee uninterrupted
operation. You can change your decision later in Android's app settings.

After an update, check the router state, client listeners, tunnel
identities and folder access before resuming transfers. Continue with
[router controls](router.md) or [troubleshooting](recovery.md).

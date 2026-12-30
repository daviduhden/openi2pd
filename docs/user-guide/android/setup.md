<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Install, update and first start

The [Android guide](../android.md) uses the labels from openi2pd 4.2.0.
The signed APK needs Android 10 (API 29) or later and support for
`arm64-v8a` apps. Check your device specifications if you are unsure.
The release includes the router. You need no separate Java installation.

## Check the download

1. Open the [4.2.0 release](https://github.com/daviduhden/openi2pd/releases/tag/v4.2.0).
   Choose `openi2pd-4.2.0-android-arm64-v8a.apk` and the checksum lists
   for that release. A development APK from a build job can have a
   different signer or processor target.
2. Use a trusted checksum tool to compare the downloaded APK with the
   entry for its exact filename in `SHA256SUMS` and `SHA512SUMS`.
   A mismatch means you should stop and obtain a fresh copy from a
   trusted source.
3. Check the package ID `dev.uhden.i2pd` and the signing certificate.
   The [published certificate fingerprint](../../releases/4.2.0.md#public-download-verification)
   identifies the signer. The file checksum identifies this particular
   APK and changes between versions. Compare the signer with an
   independently trusted copy when available.

If you have the Android SDK Build Tools on a computer, the following
command verifies the signature and prints the signer information.
Compare the **certificate SHA-256 digest** with the trusted fingerprint.

```sh
apksigner verify --verbose --print-certs openi2pd-4.2.0-android-arm64-v8a.apk
```

## Install or update

For an update, first [preserve your data](recovery.md#before-an-update-or-device-change).
Pause transfers, choose **Graceful stop** and wait for **Stopped**.
Install over the existing package to keep its app data.

Open the verified APK on the device. If Android asks for permission to
install apps from this source, grant it only to the app you used to
open the file. Remove that permission after installation.

If the update fails, keep the installed version and its data. Check
the processor, Android version, package ID, signer and version code.
The signed 4.2.0 release has version code `4020003`. Older apps with IDs
`org.openi2pd.router` or `org.purplei2p.i2pd` have their own storage.
Installing openi2pd leaves that data in the old app. There is no
automatic import. Avoid running two routers on the same local ports.

## First start

New installations show **Set up openi2pd**. An update can go straight
to the router screen. Review the optional permissions before continuing.

| Choice | What it changes | If you decline |
|---|---|---|
| Notifications | On Android 13 and later, allows the foreground status and stop controls to appear in notifications. | Open **Dashboard** to check the running state. You can revisit **Settings → Notifications**. |
| Local network access | On Android 17 and later, lets UPnP contact the local gateway for port mapping. | Automatic gateway mapping is unavailable. The router can still connect to I2P. |
| Start at boot | Asks Android to restore a previously requested run after reboot. | Open the app and start the router when needed. An explicit stop remains in effect either way. |
| Review battery optimization | Opens the system controls for background limits. | Android or the device vendor may interrupt long-running tunnels and transfers. |

Select **Open dashboard**. Android may still ask about missing permissions
if you skipped a step. After those prompts close, a fresh installation
can start automatically. If you see **Stopped**, select **Start**.
Allow time for initial peer discovery and tunnel construction. Look for
changing peer counts and inbound and outbound tunnels before using a client.

## Background use and battery

The foreground service can keep routing when you switch apps or remove
the activity from the recent apps list. Continuous transfers, floodfill
participation and transit tunnels can use battery and mobile data. Review
the bandwidth and transit settings if those costs matter. A transit limit
alone does not cap all device traffic.

If you need persistent connections, review **Battery Optimizations** in
the app menu and any manufacturer-specific restrictions. An exemption
can increase power use and cannot guarantee uninterrupted operation.
You can change your decision later in Android's app settings.

After an update, check the router state, client listeners, tunnel
identities and folder access before resuming transfers. Continue with
[router controls](router.md) or [troubleshooting](recovery.md).

<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Run openi2pd on Android

The app runs a router on the device. It requires Android 10 (API 29) or
later and an APK for your device's processor. It does not redirect all apps
automatically. Use an application with an I2P or local proxy setting.

## Install or update

The 4.2.0 APK is for `arm64-v8a` devices. Its package ID is
`dev.uhden.i2pd`. Compare its signing certificate with the
[published SHA-256 fingerprint](../releases/4.2.0.md#public-download-verification).
The APK file checksum and certificate fingerprint identify different things.

1. Open the project's [releases](https://github.com/daviduhden/openi2pd/releases)
   and check whether the selected release includes a signed APK for your
   device. Compare the downloaded file's digest with that release's checksum
   list and verify the signer against a trusted fingerprint when available.
2. Open the APK. If necessary, allow installation from the application you
   used to open it. Remove that permission after installation.
3. For an update, install over the existing app. Android checks the package
   and signing identity. If it refuses the update, check the source, version,
   architecture and signer. Uninstalling or clearing storage can destroy
   settings, private keys, transfer state and app-private downloads.

## First start

Follow **Set up openi2pd**. Notifications show router status and stop
controls. If you decline them, check the Dashboard directly. On versions
that request local network access, UPnP uses it for gateway mapping.
The router can run without either optional permission.

Choose **Start at boot** only if you want Android to restore a previously
requested running router. Under **Review battery optimization**, consider
the trade-off between persistent tunnels and battery use. If the device
regularly interrupts the service, check the manufacturer's background
limits as well. You can reverse these choices in app and system settings.

Select **Open dashboard**, then **Start**. Wait for connections and tunnels.
The first bootstrap can take time. Watch the foreground notification or
Dashboard. Leaving the app can leave the router and transfers running.
Use **Graceful stop** to drain transit traffic or **Cancel graceful stop**
to keep running. Check that the Dashboard reports a stopped router before
moving data or installing an update.

## Manage applications and tunnels

| Screen or menu item | Task |
|---|---|
| Dashboard | Check router state and start the service. |
| Connections and Statistics | Compare session activity and transfer rates over time. |
| Settings | Review language, network and local proxy options. Copy the configured address and port to the other app on this device. |
| Tunnels | Inspect inbound, outbound and transit tunnels. |
| Runtime administration | Start or stop a configured client or server tunnel. Stopping closes its active connections. |
| Reload tunnels | Review added, replaced and removed entries. Confirm only if disconnecting affected clients is acceptable. Check the result before requesting another reload. |
| Address book | Review destination names. Verify a replacement with its owner before changing it. |
| Logs | Look up startup, connectivity and storage failures. Remove identifiers and secrets before sharing any excerpt. |

See [connecting applications](services.md) for what each proxy does.
A computer's loopback address points to that computer. Configure the
client on the same Android device as the router.

## Import, download and share torrents

Open **Torrents** from the app menu after the router starts. The app prepares
a private session during startup. If more than one exists, choose the intended
session before importing or managing data.

- Use **Add magnet** or **Import torrent file**. Choose a readable metainfo
  document of at most 8 MiB. If another app offers a torrent, review the
  session and the proposed import before confirming.
- To store payloads outside private storage, open the transfer's
  **Download / seed document tree** action and choose **Select directory**.
  Android's Storage Access Framework (SAF) asks you to grant
  access to a folder. Choose a dedicated folder on a provider that supports
  persistent read/write access and random access within files. Verify the
  storage status before relying on it for downloads.
- Existing pieces are verified when documents reopen. A read-only folder
  may still allow seeding existing data. To resume writes, restore access
  to the same folder and check available space. Selecting a different
  directory does not move your previous files.
- Under **Create torrent**, distinguish a private file from a **SAF document**
  or **SAF folder**. Creating from a SAF source exports metainfo. It does
  not start seeding that source. Choose **Export generated torrent** and save it with the
  picker. Metainfo contains names and hashes, not the file contents.

## Resume an interrupted transfer

1. Choose **Refresh torrents** after the router starts. If there are several
   sessions, check the session and transfer name before making changes.
2. Open **Torrent details** and review the storage status. Use **Files and
   priorities** to check for files set to **Skip**. Select **Normal** or
   **High** to include them again.
3. If a complete transfer needs verification, choose **Pause**, then
   **Force recheck (paused torrent)**. Wait for verification to finish.
   Choose **Resume** to continue receiving missing pieces or to seed.

**Remove torrent** keeps the downloaded files. **Remove torrent and
delete data** can permanently delete them. Keep copies outside the
selected folder before deleting a transfer.

If the folder grant expires, reselect the original directory. Allow a
reconnection or verification to finish before retrying. Do not remove a
transfer with data to clear a permission error. Keep independent copies
of important payloads. See [transfer controls and privacy](torrents.md)
and [troubleshooting](troubleshooting.md).

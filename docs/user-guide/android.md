<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Run OpenI2Pd on Android

OpenI2Pd runs an I2P router on your device. You can connect an app
through a local proxy, manage tunnels, use the built-in torrent client,
and optionally use mail and IRC over I2P. Each external app needs its own
proxy or native I2P settings. Other device traffic keeps using its usual
route.

## Start here

1. [Check and install the APK](android/setup.md). Use the signed build for
   your processor; the published release supports Android 10 or later on
   `arm64-v8a` devices. Check the exact filename and checklists on the
   release page.
2. Complete **Set up OpenI2Pd**. Review the optional permission and
   background steps, then open **Home**. If the router is stopped, select
   **Start**.
3. Wait for peers and tunnels. Open **Network** to check the client
   service you plan to use. [Connect an app](android/router.md#connect-an-app)
   or [add a transfer](android/transfers.md#add-a-transfer).
4. When you want to stop routing, choose **Graceful stop** and wait for
   **Stopped**. Leaving the app can leave the service and transfers
   running.

## Find a screen

The 4.3.0 interface uses a bottom or side navigation bar with **Home**,
**Network**, **Tunnels**, **Torrents** and **More**. On a wide screen the
navigation controls may stay along the side; on a folding screen shortcuts
can appear on one side of the hinge and the current task on the other. With
less space, use **More** for the same tools. Resizing or folding keeps the
current destination. If a form has less room, scroll down to reach its
actions.

The signed 4.2.0 APK uses older labels: **Dashboard** instead of **Home**
and **Connections** instead of **Network**. Its other tools are reached from
the toolbar or app menu.

| Task | Where to find it |
|---|---|
| Start, stop or restart the router | **Home** |
| Inspect transports, addresses and client services | **Network** |
| Check tunnel counts | **Tunnels** |
| Inspect traffic | **More → Monitoring → Statistics** |
| Read logs | **More → Monitoring → Logs** |
| Manage addresses | **More → I2P apps → Address book** |
| Use I2P mail | **More → I2P apps → I2P mail**, if included |
| Use IRC over I2P | **More → I2P apps → IRC over I2P**, if included |
| Change preferences | **More → Management → Settings** |
| Manage runtime services and tunnels | **More → Management → Runtime administration** |
| View version and security status | **More → Management → About** |

## Choose a task

- [Install, update and first start](android/setup.md) covers APK checks, the
  first-run wizard, optional permissions, notifications, startup at boot and
  battery use.
- [Manage the router and connections](android/router.md) explains status,
  proxy addresses, tunnels, traffic and stop controls.
- [Torrents and storage](android/transfers.md) covers imports, folder access,
  verification, metainfo export and removal.
- [Mail and text attachments](mail/android.md) and [IRC over I2P](irc/android.md)
  describe optional screens that are present when the build includes them.
- [Privacy, backup and troubleshooting](android/recovery.md) explains what to
  preserve before an update, how to make the app easier to read and how to
  recover from a failed connection or storage grant.

For other platforms see the [installation guide](install.md).
Developers can start with the [Android build guide](../devs/building/android.md).

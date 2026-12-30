<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Run openi2pd on Android

openi2pd runs an I2P router on your device. You can connect an app
through a local proxy, manage tunnels or use the built-in torrent
client. Each external app needs its own I2P or proxy settings. Other
device traffic keeps using its usual route.

## Start here

1. [Check and install the APK](android/setup.md). The signed 4.2.0
   release supports Android 10 or later on `arm64-v8a` devices.
2. Complete **Set up openi2pd**. Check **Dashboard** after the
   permission prompts close. If the router is stopped, select **Start**.
3. Wait for peers and tunnels. Open **Connections** to check the client
   service you plan to use. [Connect an app](android/router.md#connect-an-app)
   or [add a transfer](android/transfers.md#add-a-transfer).
4. When you want to stop routing, choose **Graceful stop** and wait
   for **Stopped**. Leaving the app can leave the service and transfers
   running.

## Find a screen

These instructions use the English labels from the signed 4.2.0 APK.
On wider windows the navigation controls can appear along the side.
In development builds a folding screen can show shortcuts on one
side of the hinge and the current task on the other. With less space,
use **More** to reach the same tools. Folding, unfolding or resizing
the window keeps the current destination. If a form has less room,
scroll down to reach its actions.
If you built a development revision with **Home** and **More**, use
the last column. A development build can change before release.

| Task | Version 4.2.0 | Development navigation |
|---|---|---|
| Start, stop or restart the router | Dashboard | Home |
| Inspect transports and client services | Connections | Network |
| Check tunnel counts | Tunnels | Tunnels |
| Inspect traffic or change preferences | Statistics or Settings | More, then Statistics or Settings |
| Manage transfers | App menu, then Torrents | Torrents |
| Open Logs, Address book, Runtime administration or About | Toolbar or app menu | More |
| Use I2P mail | Toolbar or app menu | More, if included |
| Use IRC over I2P | Unavailable | More, if included |

## Choose a task

- [Install, update and first start](android/setup.md) covers the signer,
  optional permissions, notifications, startup at boot and battery use.
- [Manage the router and connections](android/router.md) explains
  status, proxy addresses, tunnels, traffic and stop controls.
- [Torrents and storage](android/transfers.md) covers imports, folder
  access, verification, metainfo export and removal.
- Development builds can include [mail and text attachments](mail/android.md)
  and [IRC over I2P](irc/android.md). Check the destination and ports
  before using either client. Leaving the chat screen closes the session.
- [Privacy, backup and troubleshooting](android/recovery.md) explains
  what to preserve before an update, how to make the app easier to read
  and how to recover from a failed connection or storage grant.

For other platforms see the [installation guide](install.md).
Developers can start with the [Android build guide](../devs/building/android.md).

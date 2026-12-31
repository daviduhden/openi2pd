<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Privacy, backup and troubleshooting

Start with the least disruptive step. Read the status on **Home** and check
**Network** before changing settings. Keep the existing installation while
you investigate a failed update or an unavailable data directory.

## Router data directory and migration

Fresh installations keep router keys, configuration and netDb in
app-internal private storage (`getFilesDir()/open-i2pd`). An older
installation with validated data in the app-specific legacy external
directory is migrated once on the next start. The app checks ownership,
rejects symbolic links, foreign entries and unsafe or oversized trees,
copies into a synced staging directory, writes a bounded snapshot marker,
verifies the copied bytes and moves the staging directory into place
atomically. It removes the legacy external copy only after the internal
tree is durable and the external tree still matches the snapshot. If a
copy fails before commit while the legacy tree still validates, the
untouched legacy external directory remains selected as a fallback instead
of creating a second identity in internal storage; a later durability or
cleanup failure keeps the internal data and reports cleanup pending.
Both directories populated without a matching migration snapshot,
post-migration changes, file-ownership failures or unsafe paths fail
closed and prevent startup instead of merging or overwriting data.

The selected path and status appear on **About**: awaiting validation,
internal fresh/existing, migrated, migrated with legacy cleanup pending,
legacy external fallback, or unsafe. **Back up router keys before clearing
app storage.** If the status says legacy external data remains, keep the
original installation and data until you have verified or recovered the
keys. This policy, its pure-JVM tests and translated status strings are
source-level implementation only; no device migration run is claimed here.

## Before an update or device change

Android can remove app-specific files when you clear storage or uninstall.
openi2pd disables Android app backup and excludes its data from backup and
device transfer. A routine in-place update with the same package ID and
trusted signer preserves the app's data in normal use. A fresh installation
can create a new identity.

1. List the services you need to restore, their public destinations, local
   port assignments and any custom settings. Keep the list private. Save the
   original `.torrent` documents and independent copies of important payload
   files where you have access.
2. Pause transfers. Choose **Graceful stop** and wait for **Stopped** before
   copying any router data. Avoid editing files while the service runs.
3. Keep any existing backups of destination keys and configuration encrypted
   and separate from shared folders. Check that you can recover them. Whoever
   has a destination's private key can use its identity. Never send keys to a
   support channel.
4. Keep the original device and app data until you have checked the
   [new installation](setup.md#install-or-update), identities, listeners,
   tunnels and storage access. Android can require you to grant folder
   access again. Recheck files before restarting transfers.

The app has no full backup and restore wizard. Android may prevent a file
manager from reaching the app-specific `open-i2pd` directory. If you need to
preserve an identity and have no verified recovery method, keep the original
installation intact. **Export hosts.txt** includes public address book
entries and omits private entries and notes. A public address or a `.torrent`
file cannot restore a private key.

## Local history

**Save local traffic history** in **Settings** is optional. The aggregate
rates can reveal activity for up to 16 days. Restart the router to apply the
choice. To remove the archive, switch it off and restart. Short-term live
chart observations stay in memory and can disappear when the session or app
process ends.

Torrent history has its own controls. Open **Download order and history**
for a transfer to review saved upload totals and hours of activity. Choose
**Disable and erase history** to stop keeping them for that torrent.
Changing the default for new torrents leaves existing choices in place.

## Language and accessibility

Open **Settings → Interface language** to follow Android or choose English,
Spanish, Russian or Simplified Chinese. Use Android's font size, display
size and TalkBack settings to suit your needs. Scroll a screen or dialog to
reach actions below enlarged text. On wide screens look for navigation along
the side. The status text and numeric rates give the state and traffic
without relying on color.

In **Settings → Appearance**, choose **Follow system**, **Light**,
**Dark** or **OLED black**, turn dynamic colors on or off where available,
enable **High contrast**, reduce motion, or turn on **Block screenshots**.
High contrast uses the app palette and suspends dynamic color; OLED black
keeps raised surfaces distinct while using black backgrounds. Reduced
motion disables optional animations and progress indicators. Capture
protection covers app screens and dialogs that Android can protect;
notifications and other apps are outside that protection. The
[Android visual rules](../../design/BRAND-GUIDELINES.md#android-material-3-expressive-rules)
and [design-system mapping](../../design/DESIGN-SYSTEM.md#role-mapping-to-android-material-3-expressive)
describe how these choices preserve contrast, the openi2pd brand accent and
accessibility labels. Keep private data out of any screenshot or store
metadata. **Mail**,
**IRC**, **Logs**, **Address book** and **Runtime administration** screens
stay protected while visible. Saving a setting that requires a router
restart offers **Restart now** or **Later**, including from switches and
list choices.

On Android 17 and later, UPnP needs local-network access. **Settings →
Network → Local network access** shows whether the permission is granted,
lets you request it again, or opens the system app settings after a
denial.

On a short screen, scroll past the search box and controls to reach the
list in **Settings** or **Logs**. A settings draft can reopen when you
return to the app; check the value before saving. If a network or address
book review closed while you were away, reopen it to check the latest
information before confirming.

## Connection problems

| Symptom | First steps |
|---|---|
| The router service is unavailable | Tap **Retry** if the banner offers it. Wait for a current state before repeating an action. A lost reply can leave the result uncertain. |
| No peers or tunnels | Check Internet access, automatic date and time, and the clock and transport status in **Network**. Initial discovery can take time. If the network database remains empty, review **Reseed NetDb**. This contacts the configured reseed servers and can delay other requests. |
| The router runs but a client cannot connect | Match the client type, host and port to the running [local service](router.md#connect-an-app). Check for another app using that port. Confirm the client sends names to the proxy. |
| One destination fails | Try another trusted I2P destination. Check the address against an independent source. Replacing an address book entry redirects future lookups. |
| The router stops with the screen off | Review [battery restrictions and startup choices](setup.md#background-use-and-battery). Check Android's notification settings and available storage. |
| Settings appear unchanged | Read the save result. Some changes need a router restart or tunnel reload. Review pending changes and check the service state afterward. |
| Reseed from a local archive fails | Check that the `reseed.zipfile` value is a readable local ZIP path from a trusted source, not an HTTPS URL; use `reseed.file` for an HTTPS `.su3` source. |

## Storage problems

If **Torrents** shows no session, wait for the router to start and select
**Refresh torrents**. If an import fails, check the selected session and
the document's size and readability.

For a stalled download, pause the transfer and select **Download / seed
document tree**. Check free space and the folder status.

- If a folder change fails, refresh the list and check which folder is
  selected. Leave the old files in place. If the transfer already has
  metadata, keep it paused and use **Force recheck** even if you decide to
  keep the previous folder.
- **Permission revoked** means you need to reconnect the volume and select
  the original folder again.
- **Read-only** can allow seeding existing data. For downloads, choose a
  provider that grants persistent write access and random access.
- **Reconnecting** or **cancellation pending** means an operation is still
  settling. Wait before retrying. If the storage broker remains unavailable,
  reselect the folder or restart the app.

After access returns, [verify the files](transfers.md#choose-where-files-go)
before resuming. Keep the transfer and files in place while resolving a
permission error. After an interrupted deletion or export, inspect what
remains before repeating the action.

## Check logs and ask for help

Open **Logs** from **More → Monitoring → Logs**. Start with **Error** and
**Warning**, then clear any filter that could hide the event. Logging can be
disabled. If you temporarily raise **Log level** in **Settings**, restore
your previous level after collecting the minimum information. **Clear logs**
clears the app's view; files already on disk can still contain entries.

The search box keeps its text across rotation while the screen stays in
memory. Clear the query before sharing your screen. A disabled timed logging
control can mean the app is waiting for the router service or for an earlier
request to finish.

Record the app version from **About**, Android version, action, visible
state and a short description of the failure. Remove addresses, names,
hashes, file paths, document links, account details, credentials and
timestamps that identify activity. Review any screenshot before sharing it.
Keep raw logs and router data private. Follow the
[help and reporting guidance](../troubleshooting.md#request-help) to choose a
reporting channel.

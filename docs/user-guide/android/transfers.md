<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Torrents and storage

Start the router and wait for peers and tunnels. In 4.2.0, open
**Torrents** from the app menu. In the [development interface](../android.md#find-a-screen),
select **Torrents** in the main navigation. Tap **Refresh torrents**.
If you see **Choose torrent session**, check the session before you
import, create or remove anything.

## Add a transfer

Start with a trusted source. A `.torrent` document contains file names,
sizes, piece hashes and discovery information. The files it describes
are the *payload*. Opening a document for import and granting access
to a payload directory are separate decisions.

| What you have | What to select |
|---|---|
| A `.torrent` document | **Import torrent file**. Choose a readable document up to 8 MiB in the Android picker. If another app opens a torrent in openi2pd, review the import prompt and session first. |
| A magnet link or a v1 infohash | **Add magnet**. Paste the link or a hash of 40 hexadecimal or 32 Base32 characters. Check the preview before continuing. |
| Several `.torrent` documents in one folder | **Review torrents in a folder**. Select the folder, review up to eight documents and confirm one import. The scan covers direct children and ends when you close it. |

Folder review reads documents without sending tracker or peer requests.
It gives the app temporary access for that scan. Use **Stop and close
this scan** to leave the review. Repeat the selection if it expires
or a document changes.

A magnet can disclose the hash to trackers and distributed hash table
peers before the app learns whether a torrent is private. For a private
swarm, use the original trusted `.torrent` with its approved tracker
list. Keep passkeys, full tracker URLs and magnet links private.

After adding a transfer, refresh the list and select its name.
**Torrent details** shows its state. Check the size and available
storage. Use **Pause** before changing storage or verifying files.

## Choose where files go

The default payload location belongs to the app. Android's Storage
Access Framework (SAF) also lets you select a folder for one transfer.
The folder provider can read the files and may synchronize them outside
I2P. Choose a trusted local provider and a dedicated directory.

1. Select the torrent. Pause it and wait until writing and verification
   have stopped. Open **Download / seed document tree** and read the
   current storage status.
2. Tap **Select directory**. Choose an empty directory for a new
   download, or the tree that already contains the matching files.
   Changing the selection leaves the old files in place. It does
   not move them to the new folder.
3. Review Android's permission request. Downloads need persistent
   read and write access. A read-only grant can support seeding
   existing verified data. The provider must allow the app to seek
   to specific positions in regular files.
4. If the torrent has metadata, keep it paused and choose **Force
   recheck (paused torrent)**. Wait for verification to finish.
   Check **Torrent details** before choosing **Resume**. A paused
   magnet without metadata can resolve its files only after it resumes
   and receives the file list and piece hashes.

The development app checks that the same transfer is still paused
when the folder picker returns. A changed list or a concurrent operation
can cancel the selection. Refresh the list and check the folder before
retrying. While the app needs a new piece check it can refuse a resume
or a request to delete the files.

If Android revokes access, the transfer reports a storage problem
and keeps its chosen location. Reconnect the volume or reselect the
same folder. See [storage recovery](recovery.md#storage-problems)
before moving, deleting or replacing any data.

## Control a transfer

- **Files and priorities** lets you mark files and choose **Skip**,
  **Normal** or **High**. To resume a skipped file, select **Normal**
  or **High**. Review the marked count before applying a change. Files
  can share a piece across their boundary.
- **Pause** and **Resume** control an individual transfer. Review
  the selected session and transfer count before using bulk actions.
  Stopping the router interrupts every session.
- **Comments and ratings** can share your text and an optional,
  unverified pseudonym with I2P peers. Hiding a comment affects your
  local view. Others can keep copies. Private torrents disable comments,
  distributed hash table discovery and peer exchange.
- **Share magnet link**, when available, opens a preview. Review the
  hash and any included trackers before choosing another app. The
  receiving app controls what happens to the link.

## Create and export a torrent

Choose **Create torrent** and check the source carefully. A folder
can include files and names you did not intend to share.

- **File in private storage** accepts the name of an existing file or
  directory directly under this session's private torrent storage.
- **SAF document** and **SAF folder** let you pick an external source.
  The app reads that source to generate metainfo. It cannot seed from
  the source selection itself.

Review the tracker list. A private torrent requires an I2P tracker.
Leave **Created by** and comments empty if you want to omit identifying
text. Keep the source available and unchanged during hashing. For a SAF
source, wait for **Metadata ready**, then open **Create torrent → Export
generated torrent**. Choose a new output document. If an export fails,
check for an empty or partial document before trying again.

## Remove a torrent

Check the session, name and storage location first. **Remove torrent**
removes the entry and keeps downloaded files. **Remove torrent and
delete data** requests permanent deletion of the payload. Keep an
independent copy of files you need before using that option. If the
provider fails mid-operation, inspect the folder before retrying.

See [transfer controls and privacy](../torrents.md) for how I2P swarms
work and [privacy, backup and troubleshooting](recovery.md) for what
to keep before an update or device change.

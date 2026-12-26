<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Troubleshoot by symptom

Check the installed version, the account that started the router and the
last change you made. Work on one cause at a time. Keep a backup before
editing files. Restore the previous setting if the change does not help.

## The router exits or the console cannot connect

| Symptom | Inspect | Next action |
|---|---|---|
| The router exits at startup | Read the first error in foreground output or the service log. Check for an existing process, a port conflict or a malformed option. | Stop the duplicate through its manager or restore the last working configuration. Check `i2pd --help` for the installed version. Keep keys and PID files intact while identifying the owner. |
| The service starts but the console cannot connect | Compare the service account, data directory and `[tui]` settings. A custom socket changes the endpoint. | Use the [matching console command](terminal-interface.md). On Unix use the daemon account. On Windows check the service identity and pipe permissions. Do not expose the endpoint to other users. |
| Permission denied, or a worker exits during startup | Check ownership of the exact directory, its ancestors, the configured worker identity and sandbox logs. | Restore the intended owner and minimum access. On OpenBSD check preconfigured storage roots and restart after changing paths. Keep isolation enabled. |
| Logs seem empty | Check the log destination. A service can route stdout to a journal. | With systemd, inspect `journalctl -u i2pd.service`. In Logs (`6`), press `c` to clear the filter and `l` to adjust the display threshold. |

## The router runs but nothing connects

1. **No peers.** Check the clock and Internet access. On Status (`1`),
   check whether transports were taken offline. Inspect NetDb (`5`) for
   reseed progress and the last error. Restore missing trust certificates
   from the matching distribution before requesting a fresh reseed (`e`).
   Keep signature and TLS verification enabled.
2. **Only one address family works.** Compare `ipv4` and `ipv6` with the
   active interfaces, routes and firewall rules. A configured address may
   have changed after switching networks. Correct an obsolete bind address
   and check Connections (`0`) again. Keep proxy and control ports private.
3. **Peers exist but a site fails.** Check Tunnels (`3`), then compare
   another trusted destination. If only a name fails, compare its mapping
   with the owner's public address. If all fail, check the client's
   [proxy type, port and name resolution](services.md).
4. **Tunnel changes seem ignored.** Confirm which `tunnels.conf` and
   additional directory the service reads. Review reload results for
   rejected entries. A new path may require an ordered restart. Replacing
   a running tunnel interrupts its clients.

## Transfers, mobile devices and updates

| Symptom | Likely cause and recovery |
|---|---|
| No torrent session | Check for torrent support and a writable `torrentsdir` in the [session definition](torrents.md). On Android inspect startup and storage errors before restarting. |
| Magnet stuck on metadata | Check I2P trackers and peer availability. A hash alone cannot supply metadata. Obtain the original metainfo from the publisher if discovery fails. |
| Transfer stops or cannot seed | Inspect free space, selected files and storage permissions. Restore the original folder. For a paused complete transfer use `V` to recheck. This rereads the data and may take time. |
| Android stops in the background | Check Dashboard and notification permissions before concluding the service stopped. Review battery restrictions and boot settings in the [Android guide](android.md). |
| Android reports a revoked folder | Use the folder picker to grant access again. A provider offering only sequential access cannot support arbitrary piece writes. Keep the original data until revalidation completes. |
| Upgrade appears to lose identities or configuration | Stop the new instance. Compare service account, paths, package origin and saved configuration before restoring a consistent backup. Never replace the old keys with newly generated ones. |

## Request help

For a non-sensitive problem, include the platform, exact version, installation
method, relevant action, expected result and first redacted diagnostic in
a [project issue](https://github.com/daviduhden/openi2pd/issues). For Android
include the OS version and storage provider type. For network issues include
the address family and whether the problem affects all destinations.
Omit keys, credentials, addresses, torrent names, magnets and full logs.
Report suspected vulnerabilities through the
[security policy](https://github.com/daviduhden/openi2pd/security/policy).

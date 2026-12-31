<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Troubleshoot by symptom

Check the installed version, the account that started the router and the
last change you made. Work on one cause at a time. Keep a backup before
editing files, and restore the previous setting if the change does not help.
For a service, use the manager commands in the
[administration guide](../administration/README.md) instead of starting a
second router as your login user.

## Startup, service and console

| Symptom | Likely cause | Diagnose | Solution and consequence |
|---|---|---|---|
| The router exits at startup | A malformed option, unreadable configuration, missing key or certificate, occupied port, invalid proxy, disabled SU3 verification or an existing instance holding the data lock. | Read the first error in foreground output or the service log. Run `i2pd --help` and compare the installed build with the configuration. Check for a stale process or listener. | Restore the last working configuration or free the occupied port. Stop a duplicate through its manager. Keep keys, lock files and PID files intact while identifying the owner. If you delete a key or lock file, keep a backup first: regeneration changes identities or bypasses instance protection. |
| The service starts but the console cannot connect | The service account differs from the console account, the data directory or socket path differs, or the local listener failed. | Compare the unit or script arguments with `i2pd-tui --service`, `--datadir`, `--conf` and `--socket`. Check `[tui]` settings and the log. On Unix the socket is mode `0600` and peer-checked against the daemon account. | Run the console as the daemon account or point both programs at the same absolute endpoint. Do not broaden socket permissions. Recheck after a restart. |
| Permission denied or a worker exits during startup | Wrong directory owner, missing delegated root, unavailable sandbox feature, or a worker account that the launcher cannot select. | Inspect the exact directory and its ancestors, `privsep.user`/`privsep.group`, worker diagnostics and sandbox logs. On OpenBSD check `privsep.torrentroots` and unveil paths. | Restore the intended owner and minimum access. Provision required paths before startup and keep isolation enabled. A failed required worker stops the operation rather than falling back to direct access. |
| Logs seem empty | The service writes to a journal, syslog or a file owned by another process, or the TUI has a local filter. | Check the effective `log`/`logfile` settings and the service definition. For systemd, run `journalctl -u i2pd.service -b`. In TUI Logs (`6`), press `c` to clear the filter and `l` to change the display threshold. | Read the actual destination and owner before rotating or moving logs. Do not redirect a running service to a new file without updating its sandbox paths. |
| The router changed unexpectedly after a restart | A command-line option overrides `i2pd.conf`, or the service uses a different tunnel directory. | Compare the manager's `ExecStart` or script with the files you edited. Check the TUI Services view and logs for rejected entries. | Make one change, restart the same instance and verify the effective value. Restore the backup on failure. |

## The router runs but nothing connects

1. **No peers.** Check the clock and Internet access. On Status (`1`), check
   whether transports were taken offline. Inspect NetDb (`5`) for reseed
   progress and the last error. Restore missing trust certificates from the
   matching distribution before requesting a fresh reseed (`e`). Keep
   signature and TLS verification enabled.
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
   rejected entries. A new path may require an ordered restart. Replacing a
   running tunnel interrupts its clients.

| Symptom | Cause to check | Diagnosis | Solution and consequence |
|---|---|---|---|
| Transports show offline | Online intent was changed from Status or the router is draining. | Check Status (`1`) and the service log. | Bring transports online only when you intend to reconnect. Existing connections were interrupted when they went offline. |
| Reseeding repeatedly fails | No outbound access to reseed URLs, clock skew, missing/expired trust files or a configured proxy. | Read the NetDb reseed error and test network/clock settings. Check `certsdir`, `reseed.urls` and `reseed.proxy`. | Fix access or trust files and request reseed again. A local `.su3` import must still carry a valid signature. Do not disable verification. |
| Site names resolve differently | A subscription, local address-book entry or conflicting feed changed the mapping. | Open Destinations (`8`), compare the current destination with the owner's public address and review conflicts (`c`). | Keep the trusted mapping, resolve conflicts explicitly or remove a bad subscription. Changing a mapping redirects future requests. |

## Clients, proxies and tunnels

| Symptom | Likely cause | Diagnose | Solution and consequence |
|---|---|---|---|
| An application cannot use the proxy | Wrong proxy type or port, direct DNS fallback, listener bound elsewhere or authentication mismatch. | Check the listener under Services (`v`) or **Network → Client services** on Android. Compare the client's proxy settings with the [defaults](services.md). | Put the listener on loopback, update the client to use the correct proxy type and port, and disable direct fallback for I2P names. Do not expose an authenticated proxy to other hosts. |
| A local tunnel listens but the remote service is unreachable | Wrong destination, wrong destination port, remote service offline or tunnel not started. | Check Services (`v`) and the reload result. Verify the destination name and port with the owner. | Correct the section and reload or restart. The local listener can accept connections even while the remote side is offline. |
| A published server cannot be reached | Backend not running, wrong host/port, key changed, backend TLS mismatch or firewall/sandbox path missing. | Inspect Services (`v`), logs, the server's local listener and any TLS status (`c`). For delegated storage, check that the identity file was provisioned. | Fix the backend or path and reload. A replacement interrupts live connections. Never generate a new key if callers must keep the same address. |
| HTTP proxy returns 407 or SOCKS refuses credentials | Authentication is enabled with missing or mismatched credentials, or a multi-account `http.auth` file is malformed. | Re-read the `httpproxy.auth.*` or `socksproxy.auth.*` settings and the running service state. For `http.auth`, review the provisioning file and reload result. | Correct the protected credential file or configuration, restart or reload as required, and retry with the matching client settings. Invalid replacement files keep the old policy active. |
| Torrent session is missing | Torrent support is absent, `torrentsdir` is missing or unwritable, or startup failed on storage/isolation settings. | Read the router log and the session definition in [torrents](torrents.md). On Android tap **Refresh torrents** and check logs. | Create a private existing directory, correct ownership/paths and restart. If a persistent key file exists after failure, keep it to preserve the identity. |

## Transfers, mobile devices and updates

| Symptom | Likely cause | Diagnosis | Solution and consequence |
|---|---|---|---|
| Magnet stuck on metadata | No I2P peer supplied metadata, or the magnet points at clearnet trackers. | Check I2P trackers, peer availability and the transfer details. | Wait for a reachable I2P peer or obtain the original metainfo from the publisher. A hash alone cannot supply metadata. |
| Transfer stops or cannot seed | Free space is exhausted, selected files were skipped, or storage permissions changed. | Inspect transfer details, selected files, free space and folder status. | Restore the folder or free space. For a paused complete transfer use `V` to recheck; rereading the data can take time. Deletion is irreversible unless you have a backup. |
| Android stops in the background | Battery optimization, missing notification permission or vendor background limits. | Check **Home**, the foreground notification and battery settings. | Review [background and battery settings](android/setup.md#background-use-and-battery). An exemption can increase battery use and may not guarantee continuous operation. |
| Android reports a revoked folder | The provider lost the persisted folder grant or the volume is disconnected. | Open transfer storage status and check the folder. | Use the folder picker to grant access again, then verify before resuming. A provider offering only sequential access cannot support arbitrary piece writes. Keep the original data. |
| Upgrade appears to lose identities or configuration | A different package account, data directory, package origin or restore target was used. | Stop the new instance and compare service account, paths, package origin and saved configuration with the backup. | Restore a consistent private backup with matching binaries. Never replace old keys with newly generated ones. |
| Mail or IRC cannot connect | The tunnel is not listening on the expected loopback port, the destination/port is wrong, or credentials are rejected. | Check the tunnel services, client logs and local ports. Review the [mail](mail/README.md) and [IRC](irc/README.md) guides. | Correct the tunnel or account settings and retry. For an uncertain send or delivery result, verify before repeating the action. |

## Request help

For a non-sensitive problem, include the platform, exact router and client
version, installation method, relevant action, expected result and the first
redacted diagnostic message in a
[project issue](https://github.com/daviduhden/openi2pd/issues). For Android
include the OS version and storage provider type. For network issues include
the address family, whether the problem affects all destinations, and the
relevant transport or firewall state.

Omit keys, credentials, addresses, torrent names, magnets, full logs and
unredacted screenshots. Before posting a log, remove account names, local
paths, destination hashes and peer identifiers. Report suspected
vulnerabilities privately through the
[security policy](https://github.com/daviduhden/openi2pd/security/policy).

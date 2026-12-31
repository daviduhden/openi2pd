<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Administering a router

Use this guide for an installed router. For a personal instance, see
[running openi2pd](../user-guide/run.md). For a new host, first choose
an [installation method](../user-guide/install.md#supported-platforms).
The executable and service names retain the spelling `i2pd`.

## Identify the instance

Before changing a service, find the account that owns its process and
the arguments passed at startup. For example, on systemd use
`systemctl cat i2pd.service` to see the unit and local overrides. Inspect
the output privately. Explicit options can override file settings.

| Installation | Account and state | Configuration and access |
|---|---|---|
| Packaged Linux service | `i2pd`, usually group `i2pd`, state in `/var/lib/i2pd` | `/etc/i2pd/i2pd.conf`, `/etc/i2pd/tunnels.conf`. The systemd unit reads additional files from `/etc/i2pd/tunnels.conf.d`. |
| OpenBSD port template | `_i2pd`, login class `i2pd`, state in `/var/i2pd` | Use the installed rc.d arguments. The template contains paths that the port substitutes during installation. |
| Personal Unix process | Login user, normally `~/.i2pd` | The default files live in the data directory. An explicit `--datadir` changes the lookup root. |
| [Linux Homebrew](../packaging/HOMEBREW.md) | Login user, under the Homebrew prefix | Check prefix-relative `etc/i2pd` and `var` paths before moving the service. |
| [Windows](../packaging/WINDOWS.md) | Desktop user or separately configured service account | Desktop state normally lives in `%APPDATA%\i2pd`. Check the service arguments before using a desktop profile. |

### Users, ownership and directories

Keep site configuration administrator-owned and readable by the intended
service. Typical packaged Linux locations are:

| Path | Purpose | Typical permissions |
|---|---|---|
| `/etc/i2pd` | `i2pd.conf`, `tunnels.conf`, `tunnels.conf.d` | Root-owned, readable by the service; writable only by administrators |
| `/var/lib/i2pd` | Router keys, netDb, profiles, destinations, torrents | Owned by `i2pd`, mode `0700` on private directories |
| `/run/i2pd` | PID file and local runtime socket | Owned by `i2pd`, private; recreated at boot |
| `/var/log/i2pd` | Optional log files | Owned by `i2pd`, directory `0700`, files `0600` |
| `/var/i2pd` | OpenBSD service state | Owned by `_i2pd`, private |

Give only the owner access to private state directories (0700) and secret
files (0600) on Unix. Never make the data directory group- or
world-writable. A separate worker may own its delegated directory. Avoid
recursive permission changes. The default TUI socket under the data
directory grants administrative access; protect it like a credential. Keep
PID files in a private directory owned by the daemon. The packaged systemd
unit creates `/run/i2pd` on startup.

## Operate one service manager

Use the row matching the installed service. The examples assume the
standard service name and, for s6, a live directory at `/run/service/i2pd`.
Use the appropriate administrative account for system services. Do not
combine commands from different managers in one procedure or enable two
service definitions for the same router. The table is a reference; the
worked examples below use systemd only. Substitute your installed manager's
commands from its section in the [service guide](../service-management.md).

| Manager | Start | Inspect | Stop |
|---|---|---|---|
| systemd | `sudo systemctl start i2pd` | `systemctl status i2pd` | `sudo systemctl stop i2pd` |
| GNU Shepherd | `sudo herd start i2pd` | `sudo herd status i2pd` | `sudo herd stop i2pd` |
| OpenRC | `sudo rc-service i2pd start` | `sudo rc-service i2pd status` | `sudo rc-service i2pd stop` |
| runit | `sudo sv up i2pd` | `sudo sv status i2pd` | `sudo sv down i2pd` |
| s6 | `sudo s6-svc -u /run/service/i2pd` | `sudo s6-svstat /run/service/i2pd` | `sudo s6-svc -d /run/service/i2pd` |
| s6-rc | `sudo s6-rc -u change i2pd` | `s6-rc -a list` | `sudo s6-rc -d change i2pd` |
| dinit | `sudo dinitctl start i2pd` | `dinitctl status i2pd` | `sudo dinitctl stop i2pd` |
| SysVinit | `sudo service i2pd start` | `sudo service i2pd status` | `sudo service i2pd stop` |
| OpenBSD rc.d | `doas rcctl start i2pd` | `doas rcctl check i2pd` | `doas rcctl stop i2pd` |
| Windows Service (if registered) | `Start-Service i2pdService` | `Get-Service i2pdService` | `Stop-Service i2pdService` |
| Linux Homebrew as the login user | `brew services start openi2pd` | `brew services info openi2pd` | `brew services stop openi2pd` |

The Windows installer does not register a service. The current build
excludes [FreeBSD](../packaging/FREEBSD.md) and [macOS](../packaging/MACOS.md).
There is no supported FreeBSD rc.d or macOS launchd recipe.

After startup, inspect the log and connect to the TUI as the daemon user.
For a packaged systemd Linux service, use the following as the `i2pd`
account:

```sh
sudo -u i2pd i2pd-tui --service
```

On OpenBSD use `doas -u _i2pd i2pd-tui --service` when the client is
installed. Check for connected peers and established exploratory tunnels.
A successful start command alone cannot confirm network readiness; there is
no readiness handshake in the service definitions.

For a restart use the manager's restart action or stop, wait for the daemon
and workers to exit, then start. Allow the service's full stop budget.
The systemd and OpenBSD definitions allow 660 seconds including a possible
600-second transit drain. See the [manager matrix](../service-management.md#manager-matrix)
for signal behavior, supervision differences and boot integration.

## Change configuration and monitor resources

1. Save a private copy of the active file. Make one change using the
   [configuration reference](../user-guide/configuration.md). For example,
   `bandwidth = O` selects 256 KB/s and `share = 50` assigns up to half
   of the limit to transit traffic. Both belong before the first section.
2. Restart after main file changes. For changes confined to existing
   [tunnel files](../user-guide/tunnels.md), use the same manager's tunnel
   reload action; for a packaged systemd unit this is
   `sudo systemctl reload i2pd`. A new filesystem path can require a full
   restart to update sandbox access.
3. Check effective settings in the TUI and look for rejected entries or
   listener errors. If behavior changes unexpectedly, restore the saved
   copy and repeat the same restart or reload.
4. For systemd, use `journalctl -u i2pd.service -f` to follow startup.
   Its explicit `--log=stdout` overrides a file sink in the configuration.
   Other packages may use syslog or private files. Identify the owner
   before [rotating a log](#rotate-a-unix-log).
5. If logs show descriptor exhaustion, inspect both the service's limit
   and `limits.openfiles`. The daemon cannot raise its soft limit above
   the existing hard limit. Avoid collecting core dumps on shared storage.
   Remove temporary debug settings after investigation.

### Rotate a Unix log

Check the effective `log` setting and whether both `privsep.enabled`
and `privsep.log` are true. The same file path can be used by different
processes under different configurations.

| Destination | Rotation procedure |
|---|---|
| Standard output or syslog | Use the journal, service manager or syslog retention policy. The router has no file to reopen. |
| File opened directly by the daemon | After the log manager renames the file, request `SIGUSR1` on the main process. Verify that new records reach the intended private file before archiving the previous one. |
| Isolated file worker | The worker keeps its open descriptor. For a lossless change, stop the router, wait for the workers to exit, archive the file privately and restart. Sending `SIGUSR1` to the daemon cannot replace a worker descriptor. |
| Isolated file worker with `privsep.logrotate=true` | Allow space for two files of 64 MiB each. Stop and archive both the primary file and its `.next` companion before reuse. A nonempty companion remains active across restarts. |

The supplied Linux `logrotate` fragment copies and truncates
`/var/log/i2pd/*.log` in place. It keeps the descriptor usable but can
lose records during the copy. It does not cover `.log.next`. Use a
separate path or adjust the rotation policy before enabling the
two-file option. At the final size limit the worker discards further
records. Check file growth and available space regularly.
See [service logging and overrides](../service-management.md#systemd).

## Network and storage boundaries

Expose only the intended peer ports. NTCP2 uses TCP and SSU2 uses UDP.
Review IPv4 and IPv6 separately, including the configured local addresses,
advertised ports, upstream NAT and any UPnP mappings. Keep proxies, SAM,
I2CP and I2PControl local unless you have a separate protected access plan.
A router port forward should never include these client listeners.

### Review firewall changes

1. Record the current rules and the router's effective TCP and UDP
   ports privately. Check the global `port` and any `ntcp2.port` or
   `ssu2.port` overrides. A zero value requests automatic selection,
   so do not open port zero. Check the active listeners after startup.
2. For inbound traffic, compare the local firewall rule with the
   advertised address and any gateway mapping. Confirm that TCP and
   UDP reach their respective transports. An IPv4 forward says
   nothing about IPv6 filtering.
3. For an outbound allowlist, preview the selected peer addresses
   with `routerinfo -6 -p router.info` from a directory containing a
   **peer's** RouterInfo. For example, on Linux review
   `routerinfo -6 --firewall=nftables router.info` as text. This
   command prints rules. It does not configure the host or cover
   other peers and bootstrap services. Protect the output as a record
   of peer selection.
4. Before applying changes through the site firewall manager, record
   the rules or dedicated chain you intend to add. Check connectivity
   and confirm that client listeners have not become externally
   reachable. To roll back, remove only those additions and restore
   the previous gateway mappings. See the [firewall examples](../tools/routerinfo.md)
   for iptables, nftables, Windows Defender Firewall and OpenBSD PF.

### Check worker prerequisites

Keep the service manager's hardening and any installed AppArmor or SELinux
profile enabled. On OpenBSD keep pledge and unveil enabled. Do not disable a
sandbox or switch it to complain/permissive mode to work around a path or
service error; correct the configured path, ownership or service definition
instead. Service-manager confinement is not a substitute for privilege
separation, and the router core retains network, persistence and key access
unless a supported worker role is delegated.

1. Review the [configuration options](../user-guide/configuration.md)
   and [process capabilities](../security/process-capabilities.md).
   The core still handles network traffic, persistent data and keys.
   Enable only the roles whose requirements you can meet.
2. Verify the service identity and each delegated root. Unix workers
   require an unprivileged account. A root launcher must select it
   explicitly with `privsep.user`. An unprivileged launcher cannot
   switch users or clear supplementary groups. Check the exact
   directories and owners before changing any permissions.
3. Check logging overrides and restart through the manager. On Linux,
   the worker policies require a supported seccomp architecture and
   usable Landlock. On OpenBSD, provision torrent roots before startup
   and use absolute storage paths without symlinks or dot components.
   A missing reservation requires an operator to correct the
   configuration and restart.
4. Inspect startup diagnostics for the selected roles. A worker
   refusal means the operation failed. After a lost write reply,
   inspect the resulting state before deciding whether to retry.
   A failed OpenBSD log supervisor requires a service restart once
   the runtime sandbox is active.

See the [security model](../security/threat-model.md), [OpenBSD policy](../security/openbsd-validation.md),
[AppArmor](../packaging/APPARMOR.md) and [SELinux](../packaging/SELINUX.md).

## Backup, migration, upgrade and recovery

Before an upgrade or move, follow the [backup and recovery checklist](../user-guide/install.md#upgrade-and-recovery).
Keep an encrypted offline copy of configuration, all state and external
payloads. Record separate mounts, worker roots, local service overrides and
file ownership. Include the zero-length `i2pd.lock`, `i2pcontrol.passwd`
when present, and opt-in `sybil-analysis/` files; treat them as private.
Exclude live sockets and PID files from a restore. Never delete a lock file
to bypass a live owner. Start only one copy of an identity. Verify
destination continuity, tunnel status and access to existing payloads
before retiring the old host.

### Upgrade

1. Record the installed version, package source and service manager. Pause
   transfers and active work.
2. Stop the service cleanly and wait for the daemon and its workers to exit.
   Copy the complete private configuration, data directory, logs you need
   and external payloads to an offline backup.
3. Install the matching daemon, tools, TUI and optional client packages from
   the same release. Preserve local configuration files and merge package
   `.pacnew` or equivalent files deliberately.
4. Start the service through the same manager, verify `i2pd --version`,
   existing router/destination identities, listeners, tunnel status and
   payload access before resuming transfers.

### Recovery after a failed upgrade or move

If startup fails, stop the new instance and check the selected directory,
ownership, available space, worker diagnostics and configuration syntax
before restoring the matching binary and backup. A new identity after a
move usually indicates a different data directory or a fresh key file.
Restore the complete consistent snapshot and matching binaries; do not mix
new and old key, resume or worker state. Keep modified payloads separate
until their integrity is checked.

### Removal

To retire an installation, first stop and disable the service. On Debian,
`sudo apt remove i2pd i2pd-tui` preserves configuration and router data.
**Purge can delete router data.** Check
[Debian removal behavior](../service-management.md#debian-and-ubuntu) before
cleaning up. On other platforms use the original installer or package
manager. Review retained configuration, state, keys and backups separately
before deleting anything. Removing the TUI package does not stop a router
service; the client is a separate process.

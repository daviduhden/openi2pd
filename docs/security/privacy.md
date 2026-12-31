<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Protecting router logs

Logs can reveal when a router was active, which destinations it used
and how its services are configured. Restrict access to the log directory,
the journal or syslog, administrative sessions and archived copies. Treat
crash dumps, diagnostic bundles and test output the same way. Enable
debug logging only for the time needed to investigate a problem.

## Set up a private file

Check the service manager's command line first. An explicit `--log=stdout`
overrides `log = file` in the configuration. For file logging, set
`logfile` to an absolute path in a directory controlled by the account
that writes the log. The default file is `i2pd.log` in the data directory.
The daemon anchors a relative file name before changing directories.

Use an ordinary file with one hard link. Avoid symbolic links, Windows
reparse points and alternate data streams. On Unix, the writer must own
the file and be able to set its mode to `0600`. A separate worker may
use a different account. On Windows, direct file logging requires the
current account to own the file and sets a protected access control list
for that account and Local System.

If direct file setup fails, startup stops before loading the router
identity. The error `Daemon: Cannot open private log file` omits the
configured path. The daemon does not continue logging to standard
output. Check the effective setting, parent directories, service account,
ownership and link count before restarting. Avoid recursive permission
changes.

## Check delivery and rotation

The router keeps up to 512 recent records with up to 512 bytes of message
text each. This view feeds local administration, including the TUI and
Android. A record can appear here even if the writer queue is full or the
file write failed. The queue holds up to 8,192 records with up to 8,192
bytes of message text each. Busy or unavailable workers can lose records.
Delegated output has no local file fallback. A successful send alone
cannot confirm that the worker wrote the record.

In the TUI status response, `log.dropped` counts queue overflows.
`log.local.dropped` includes those overflows plus local formatting,
admission and delivery failures. Do not add these two counters together.
`log.worker.dropped` counts failed worker submissions separately.

The daemon keeps early messages for a normal startup. Resetting the
destination after a failed initialization clears pending and recent
records so a retry cannot forward them to a different file. The embedded
API also resets the destination when `TryStartI2P` selects a new session's
output. Records from `InitI2P` do not carry over to that output.

Each log file has a 64 MiB limit. For a direct Unix file, check that a
new record reaches the intended file after reopening it. The isolated
Unix worker retains its descriptors. With `privsep.logrotate=true`, it
can switch to a preopened `.next` file once. A nonempty companion stays
active across restarts. After the last file fills, further records are
discarded. Follow the [Unix rotation procedure](../administration/README.md#rotate-a-unix-log)
for the selected destination.

## Inspect effective security status

The TUI `STATE`/Status view and Android About security card expose only
read-only, non-secret security observations: platform/isolation summary,
active optional worker roles, core network/persistent-write legacy flags,
build debuggability, backup/cleartext/exported-component/process-isolation
flags, screenshot protection and credential storage boundary. They never
include keys, passwords, paths or raw configuration values. These views
describe source/runtime configuration and are not dynamic security proof.

## Share a diagnostic excerpt

The router filters known fields such as passwords, tokens, authorization
headers and cookies before queueing records. The isolated logger checks
incoming records again. Unsafe controls are replaced, and a long message
may end with `...[truncated]`. Unlabeled secrets, user names, addresses,
local paths and information about peers can still appear.

Copy only the lines needed to explain the problem. Review them locally,
replace private values with consistent placeholders and check timestamps
for identifying details. Never upload raw logs, keys, configuration files
or unreviewed screenshots. Apply the same precautions to crash reports
and test output. Report a suspected vulnerability or undisclosed incident
privately through
[GitHub private reporting](https://github.com/daviduhden/openi2pd/security/advisories/new),
not in a public issue or log attachment.

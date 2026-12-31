<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Run one command against a local router

Use this page if `i2pd-tui --help` lists `--query` and `--apply`.
The interactive [terminal console](tui/README.md) and these commands
use the same local endpoint and access checks. The command exits
after one request. It does not open a full-screen window or start a router.

## Check the connection

Start the router and use an account with access to its management socket
or named pipe. For a personal router, try the first command. For a system
service, use the second with the appropriate service account.

```sh
i2pd-tui --query status
i2pd-tui --service --query status --json
```

On Windows use `i2pd-tui.exe`. Choose `--conf FILE`, `--datadir DIR` or
`--socket ENDPOINT` if your installation uses a different location.
Confirm the endpoint belongs to the intended router before applying changes.
See [connection problems](tui/troubleshooting.md) for missing or denied endpoints.

A successful status request shows uptime, connections, online intent,
IP family status and whether the router accepts transit tunnels. A
reachable console can report an offline router. Inspect `diagnostics` if
connections remain at zero.

## Read a summary

Use one name after `--query`. The reports omit free-form names, file
paths, log messages, credentials, peer addresses and destination keys.
Treat activity counts, versions and network settings as private.

| Name | What to look for |
|---|---|
| `status`, `info` | Reachability and uptime, or versions, network ID, transports and bandwidth limit |
| `peers`, `tunnels` | Peer and connection counts, or tunnel counts, build queues and success rate |
| `stats` | Cumulative traffic and recent receive, send and transit rates |
| `diagnostics` | IP errors, tests, log loss counters and administrative queue occupancy |
| `isolation` | Router signer state, delegated operations, log confirmations and read-only platform, worker and core-authority fields. The report describes configured and active roles; it is not an operating-system security audit and cannot establish complete isolation. |
| `netdb` | Known routers, floodfills, LeaseSets and local roles |
| `services` | Profile counts, truncation and the running and configured flags for four built-in services |
| `destinations` | Count, total and truncation flag for local destinations |
| `config` | A read-only subset of the router configuration, including recognized flags, share and network ID |
| `torrents` | Number of torrent sessions and whether the list was truncated |
| `torrents:INDEX` | First page of up to 16 transfers in the selected session |
| `torrents:INDEX:OFFSET:REVISION` | A further page from the same list revision |

## Submit one change

**`--apply` submits immediately.** Check the target first. The client
does not prompt for confirmation. Use the interactive console to review
destructive or sensitive changes. These commands do not edit the on-disk
configuration. Record the current settings before changing runtime state.

| Action | Effect and recovery |
|---|---|
| `online:on`, `online:off` | Set transport intent. Going offline disrupts active connections. Restore the earlier value to reconnect. |
| `transit:on`, `transit:off` | Set whether to accept new transit tunnels. Check `status` afterward. |
| `service:ID:on`, `service:ID:off` | Start or stop `sam`, `bob`, `i2cp` or `i2pcontrol`. Review bind addresses and access restrictions first. Check `services` for actual state. |
| `peertest:4`, `peertest:6` | Request an IPv4 or IPv6 test. Check `status` and `diagnostics` later. Scheduling alone gives no reachability result. |
| `share:N`, `bandwidth:CLASS` | Select a transit share from 0 to 100 percent or a bandwidth class from `K`, `L`, `M`, `N`, `O`, `P` and `X`. |
| `loglevel:LEVEL`, `log-reopen` | Choose `none`, `critical`, `error`, `warn`, `info` or `debug`, or reopen the log. Return to the previous level after diagnosis. |
| `reload-http-accounts`, `reload-sam-accounts`, `reload-blocklist` | Reload the configured resource. Keep a protected backup. To revert, restore the previous file and request another reload after confirming the first outcome. |
| `torrent-start:INDEX:REVISION:ID`, `torrent-stop:INDEX:REVISION:ID` | Request a change to one listed transfer. Confirm its identity in the [torrent view](torrents.md) and read back its state. |

For a session with index zero, request `i2pd-tui --query torrents:0 --json`.
Read `page.revision` and the selected row's `torrent.N.id`. A row number
only describes its position on this page. Use a nonzero `page.next` as
the next offset and keep the same revision. If the list changes, start
again at the first page. Never reuse IDs or revisions across restarts.

## Interpret results

With `--json`, a report has an `operation` name, a `status` token and
a `fields` object. Values are strings so large counters and revision
numbers survive extraction. Read both the exit code and the complete
report. Usage errors and interrupted output can leave you without JSON.
For example, the following response indicates that the client could
not obtain a status report.

```json
{"operation":"status","status":"unavailable","fields":{}}
```

| Exit | Status | What to do |
|---|---|---|
| 0 | `ok` | Read the summary or confirmed result. A transfer may already have been in the requested state. |
| 1 | `unavailable` or usage error | Check syntax, endpoint, permissions and the output destination. |
| 2 | `rejected` | Inspect the current state and policy. Refresh any stale list. |
| 3 | `pending` | The request was accepted or scheduled. Observe the router before taking further action. |
| 4 | `unknown` | The reply was lost, incomplete or inconsistent, or output of a write failed. The change may already have applied. |

Never automatically retry a write after losing its result. For continuous
progress monitoring use `--watch-progress` as a separate invocation.
The [IPC reference](../tui-ipc.md) explains the underlying operations.

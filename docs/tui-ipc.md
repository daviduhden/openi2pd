<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: tui ipc.

Documents project documentation.

-->

# TUI and IPC design

The Unix implementation is described here. The Windows terminal, named-pipe
transport and DACL policy are documented separately in
[TUI on Windows](TUI-WINDOWS.md); the wire format, field set and limits are
shared.

## Goals

- The router is a headless daemon. It never needs a terminal, stdin or a
  graphical session.
- `i2pd-tui` is a separate process and links neither `libi2pd` nor
  `libi2pdclient`.
- The channel is local, versioned and bounded. Router state snapshots are
  read-only. Administrative writes are a closed typed set (transit, log level,
  reseed, shutdown/cancel, tunnel reload, bandwidth, share and bounded
  address-book add/remove/block/unblock) executed by a fixed daemon-owned
  queue; torrent
  actions are explicit, allowlisted commands.
- A broken or malicious TUI cannot crash, block indefinitely or exhaust the
  router.

## Components

```
┌─────────────┐   AF_UNIX, 0600   ┌──────────────────────────┐
│  i2pd-tui   │ ────────────────> │ i2p::tui::Server thread  │
│ ncurses UI  │ <──────────────── │ snapshots + recent logs  │
└─────────────┘   framed text     └────────────┬─────────────┘
                                               │ bounded accessors
                                               │ + allowlisted actions
                                     ┌─────────▼──────────┐
                                     │ router subsystem    │
                                     │ context/transports/ │
                                     │ netdb/tunnels/logs  │
                                     └────────────────────┘
```

Source files:

- `libi2pd/TuiProtocol.h` — protocol constants, parser, framing, escaping.
- `daemon/TuiServerCommon.{h,cpp}` — request dispatch and snapshot collection,
  shared by both transports.
- `daemon/TuiServer.{h,cpp}` — Unix `AF_UNIX` listener and peer checks.
- `daemon/TuiServerWin32.cpp` — Windows named-pipe listener.
- `tui/TuiClient.{h,cpp}` — Unix options, config lookup, socket client.
- `tui/TuiClientWin32.cpp` — Windows options and named-pipe client.
- `tui/TuiWin32Ipc.{h,cpp}` — Windows pipe naming and handle helpers; the
  listener DACL is built in `daemon/TuiServerWin32.cpp`.
- `tui/Terminal.h`, `tui/TerminalUnix.cpp` — shared terminal interface and
  ncursesw backend.
- `tui/TerminalWin32.cpp` — Win32 console/VT backend.
- `tui/Theme.h` — semantic roles, capability detection, colour pairs.
- `tui/main.cpp` — shared views, refresh loop and key handling.

## Configuration

```ini
[tui]
# Enable the local IPC channel (default: true; Android: false)
enabled = true
# Unix: socket path, default <datadir>/i2pd-tui.sock
# Windows: logical endpoint; the named pipe name is derived from it
socket = /var/i2pd/i2pd-tui.sock
```

The daemon logs a warning and continues if the endpoint cannot be created. The
TUI can also be pointed directly at an endpoint:

```sh
i2pd-tui --socket /run/i2pd/i2pd-tui.sock
i2pd-tui --datadir /var/i2pd
i2pd-tui --conf /etc/i2pd/i2pd.conf
```

On Windows the daemon creates a local named pipe instead of a socket; there is
no `tui.socket` filesystem path. The TUI derives the pipe name from the
configured data directory, so start both processes with the same data
directory/configuration. Pipe ACLs and service-account behavior are covered in
[TUI on Windows](TUI-WINDOWS.md).

## Wire protocol, version 1

One request per line, ASCII, maximum 4096 bytes:

```
I2PDTUI/1 STATE
I2PDTUI/1 PEERS [limit]
I2PDTUI/1 CONNECTIONS [limit]
I2PDTUI/1 TUNNELS
I2PDTUI/1 NETDB
I2PDTUI/1 NETDB-ROUTERS [limit]
I2PDTUI/1 NETDB-LEASESETS [limit]
I2PDTUI/1 DESTINATIONS
I2PDTUI/1 APP-ROUTE <mail|irc> <local-port> <stream-port> <destination.i2p>
I2PDTUI/1 SERVICES [limit]
I2PDTUI/1 ADDRESSBOOK [limit]
I2PDTUI/1 ADDRESSBOOK-BLOCKED [limit]
I2PDTUI/1 ADDRESSBOOK-SUBSCRIPTIONS [limit]
I2PDTUI/1 ADDRESS-CONFLICTS [limit]
I2PDTUI/1 BLOCKLIST [limit]
I2PDTUI/1 SYBIL [limit]
I2PDTUI/1 CONFIG
I2PDTUI/1 CONFIG-PREVIEW <key> <value>
I2PDTUI/1 LOGS <after-sequence> [limit]
I2PDTUI/1 ADMIN TRANSIT ON|OFF
I2PDTUI/1 ADMIN ONLINE ON|OFF
I2PDTUI/1 ADMIN LOG-REOPEN
I2PDTUI/1 ADMIN LOGLEVEL none|critical|error|warn|info|debug
I2PDTUI/1 ADMIN RESEED
I2PDTUI/1 ADMIN SYBIL-RUN [ALL]
I2PDTUI/1 ADMIN SERVICE-SET <sam|bob|i2cp|i2pcontrol> ON|OFF
I2PDTUI/1 ADMIN SHUTDOWN GRACEFUL|IMMEDIATE|CANCEL
I2PDTUI/1 ADMIN RESTART GRACEFUL|IMMEDIATE <generation>
I2PDTUI/1 ADMIN RELOAD TUNNELS
I2PDTUI/1 ADMIN BANDWIDTH K|L|M|N|O|P|X
I2PDTUI/1 ADMIN SHARE 0..100
I2PDTUI/1 ADMIN CONFIG-APPLY <32-lowercase-hex-ticket>
I2PDTUI/1 TRUST [offset]
I2PDTUI/1 ADMIN FAMILY-SET <expected-name-or-dash> <new-name-or-dash>
I2PDTUI/1 ADMIN FAMILY-SAVE <expected-saved-name-or-dash> <new-name-or-dash>
I2PDTUI/1 ADMIN ADDRESS-ADD <name.i2p> <full-base64-destination>
I2PDTUI/1 ADMIN ADDRESS-REPLACE <name.i2p> <full-base64-destination>
I2PDTUI/1 ADMIN ADDRESS-REMOVE <name.i2p>
I2PDTUI/1 ADMIN ADDRESS-BLOCK <name-or-wildcard.i2p>
I2PDTUI/1 ADMIN ADDRESS-UNBLOCK <name-or-wildcard.i2p>
I2PDTUI/1 ADMIN ADDRESS-SUB-ADD <http(s)-subscription-url>
I2PDTUI/1 ADMIN ADDRESS-SUB-REMOVE <http(s)-subscription-url>
I2PDTUI/1 ADMIN ADDRESS-CONFLICT-ADOPT <nonzero-revision> <name.i2p> <offered-b32>
I2PDTUI/1 ADMIN ADDRESS-CONFLICT-KEEP <nonzero-revision> <name.i2p> <offered-b32>
I2PDTUI/1 ADMIN NETDB-BAN <base64-router-hash>
I2PDTUI/1 NETDB-BAN-STATUS <base64-router-hash>
I2PDTUI/1 ADMIN NETDB-UNBAN <base64-router-hash>
I2PDTUI/1 TUNNEL-LIST <offset>
I2PDTUI/1 TUNNEL-CERT <ticket>
I2PDTUI/1 ADMIN HTTP-GZIP main|<ticket>|on:<ticket>|off:<ticket>
I2PDTUI/1 ADMIN HTTP-AGENT main|<ticket>|<ticket>:<route>:<profile>
I2PDTUI/1 ADMIN TUNNEL-TLS-PREVIEW <ticket>
I2PDTUI/1 ADMIN TUNNEL-TLS-APPLY <review>
I2PDTUI/1 ADMIN TUNNEL-SET start|stop <ticket>
I2PDTUI/1 ADMIN TUNNEL-BATCH <mode>:<ticket>[,<ticket>...]
I2PDTUI/1 TUNNEL-PROFILE <name>
I2PDTUI/1 ADMIN TUNNEL-SAVE <record>
I2PDTUI/1 ADMIN TUNNEL-RETIRE <record>
I2PDTUI/1 ADMIN TUNNEL-PREVIEW
I2PDTUI/1 TUNNEL-REPORT <ticket> <offset>
I2PDTUI/1 ADMIN TUNNEL-APPLY <ticket>
I2PDTUI/1 ADMIN TUNNEL-START <name>
I2PDTUI/1 ADMIN TUNNEL-STOP <name>
I2PDTUI/1 TORRENT-TUNNELS
I2PDTUI/1 TORRENTS <tunnel-index> [limit]
I2PDTUI/1 TORRENT-RECHECK <tunnel-index> <torrent-id>
I2PDTUI/1 TORRENT-META-COMMENT <tunnel-index> <torrent-id> <text>
I2PDTUI/1 TORRENT-META-CREATED-BY <tunnel-index> <torrent-id> <text>
I2PDTUI/1 TORRENT-* ...
I2PDTUI/1 PING
I2PDTUI/1 QUIT
```

Responses:

```
I2PDTUI/1 OK <payload-length>\n<payload>
I2PDTUI/1 ERR <error-code> <message-length>\n<message>
```

Payloads are fields separated by `\n`, each `name=escaped-value`; `\`, newline
and carriage return are escaped. Unknown fields are ignored, which allows
additive evolution. A version mismatch is rejected explicitly. The complete
torrent command set (creation, trackers, priorities, comments, session/DHT,
remove-all and bulk lifecycle) is the canonical table in
[torrent IPC](torrent/ipc.md); this page covers the console envelope and the
administrative verbs.

Limits:

| Limit | Value |
|---|---|
| Request line | 4096 bytes |
| Response header line | 128 bytes |
| Response payload | 256 KiB |
| Field name | 64 bytes |
| Log records/request | 200 |
| Peer records/request | 200 |
| Connection records/request | 200 |
| netDb directory records/request | 200 |
| Service records/request | 200 |
| Address-book records/request | 200 |
| Tunnel records/request | 200 |
| Tunnel service name | 64 bytes |
| Address destination | 1024 bytes |
| Managed tunnel profile record | 1024 bytes |
| Subscription URL | 512 bytes |
| Administrative log-level token | 16 bytes |
| Torrent records/request | 200 |
| Torrent argument | 2048 bytes |
| Configuration records/request | 128 |
| Configuration key | 64 bytes |
| Configuration value | 512 bytes |
| Config preview tickets | 32 (30 s TTL; one-time) |
| Socket permissions (Unix) | 0600 |
| Server client idle timeout | 5 s |
| Client socket I/O timeout | 3 s |
| Administrative wait | 2 s |
| Administrative queue capacity | 8 |

`tests/test-tui-protocol.cpp` checks the inclusive limit and rejects the first
byte over it. The Windows transport applies the same limits; see
[TUI on Windows](TUI-WINDOWS.md).

### Configuration snapshot (`CONFIG`)

`CONFIG` takes no arguments and returns the effective runtime/startup
configuration for a fixed, compiled-in allowlist. Every record is typed and
declares whether an edit can take effect live:

```
I2PDTUI/1 OK 123
config.schema=1
config.readonly=1
config.option.0.name=bandwidth
config.option.0.type=string
config.option.0.action=live
config.option.0.value=L
config.option.1.name=share
config.option.1.type=int
config.option.1.action=live
config.option.1.value=100
config.option.2.name=netid
config.option.2.type=int
config.option.2.action=restart-required
config.option.2.value=2
...
config.count=46
```

The snapshot is served from the in-memory finalized option map and runtime
state; handling the request never opens or writes a configuration file.
`config.schema` versions the payload layout (currently `1`), `config.count` is
the number of options actually emitted, and each `config.option.N` has a
`name`, a `type` (`bool`, `int`, `uint16`, `uint32` or `string`), an `action`
(`live` or `restart-required`) and a `value`. Booleans use `1`/`0`. `CONFIG`
stays a read-only snapshot; it reports no keys, passwords, credentials,
certificate or key files, arbitrary filesystem paths, URLs, proxy endpoints or
generic `GetOption(name)` lookup.

Only four allowlisted options are live: `bandwidth`, `share`, `notransit` and
`loglevel`. They display their effective runtime value. All other options are
`restart-required` and retain their startup value. String values are bounded to
512 bytes and control characters are replaced by spaces before normal field
escaping. At most 128 options are returned; a response is still subject to the
256 KiB payload limit. Unknown fields must be ignored, so later schemas can add
fields without a new protocol version.

`CONFIG-PREVIEW <key> <value>` validates one allowlisted option without
changing router state. The key must be in the compiled allowlist (64-byte
maximum) and the value must be a nonempty whitespace-free token of at most 512
bytes matching the option's typed grammar and range. The reply has the
following fields:

```
I2PDTUI/1 OK 140
config.preview.schema=1
config.preview.key=share
config.preview.current=100
config.preview.proposed=50
config.preview.action=live
config.preview.changed=1
config.preview.restart=0
config.preview.ticket=0123456789abcdef0123456789abcdef
config.preview.ttl=30
config.preview.notice=live
```

`action` is `live`, `restart-required` or `invalid`. `changed` is `1` only for
a valid value different from the current runtime value; `restart` is `1` only
for a valid restart-required option. `notice` is `live`, `unchanged`,
`restart-required`, `invalid` or `unknown-key`. The `ticket` and `ttl` fields
are present only for a valid live option (including an unchanged value). A
ticket is one random 32-lowercase-hex identifier with a 30-second TTL; at most
32 tickets are retained, and issuing a new one evicts the earliest expiry when
full. Each ticket is bound to the key, normalized proposed value, observed
current runtime value, configuration live revision and admin-queue generation.
A start or stop of the daemon-owned admin queue bumps the generation, and each
successful live apply bumps the revision, so stale tickets are rejected.

`ADMIN CONFIG-APPLY <32-lowercase-hex-ticket>` consumes one ticket exactly once
and delegates only to an existing typed live command: `bandwidth` to Bandwidth,
`share` to Share, `notransit` to Transit and `loglevel` to LogLevel. It rejects
unknown, replayed, expired, stale-generation, stale-revision, non-live or
changed-observed-state tickets before invoking any handler. A proposal matching
the current runtime value returns `result=ok` with `outcome=noop`; a successful
change returns `result=ok`. The live action still runs through the daemon-owned
fixed admin queue and never modifies the in-memory option map (`m_Options`) or
`i2pd.conf`. The only accepted form is the random ticket; supplying a key/value
pair or any trailing token is rejected.

Any argument after `CONFIG` is rejected with error code 4 (`BadArgument`).
`STATE` also includes a read-only effective-isolation summary for the
TUI status view: `security.platform` names the operating-system family
(compile-time elsewhere; runtime-detected `ReactOS` on Windows);
`security.isolation` is
`partial` when at least one optional worker role marker is present and
`monolithic` otherwise; `security.core.network` and
`security.core.persistent_write` remain `1` while the core retains both
authorities; and `security.worker.{log,artifacts,router_storage,signer,
reseed,network_udp,network_tcp}` record the installed, delegated or
confirmed runtime role (`log` requires a confirmed sink delivery or
acknowledged slot; network UDP/TCP markers report configured delegation
even while a listener is not currently bound, matching the separate
`OperationalMetrics` `network.udp`/`network.tcp` 0/1/2 detail). The
platform name also recognizes `FreeDOS` on DJGPP builds. These fields
expose the current architecture, not a liveness, sandbox-installation or
validation claim; the TUI Status view renders the labels through the
localized catalog as Platform, Isolation, Active workers and Core network
and writes.

`STATE` exposes `restart.generation` and `restart.pending` only with
the [systemd restart contract](service-management.md#restart-from-the-tui).
The unsigned decimal generation is public correlation data and may be
zero. Stale generations, concurrent requests and unsupported supervisors
are refused. `ADMIN SHUTDOWN CANCEL` cancels the associated drain and
clears restart intent. A successful request acknowledges admission only.

`TRUST` includes the `membership` label verified at publication or a
single dash for no family. On the NetDb trust panel (`t`), press `J`
to preview a change and confirm it. Joining creates a public link to
other members. Leaving cannot erase past advertisements. Changes made
with `J` last only until restart.

Use `Y` on that panel or **Family at next start** on Android About to
review and confirm the separate `savedMembership` setting. A dash removes
the reference. Saving or removing leaves this run unchanged. An explicit
`family` setting or a delegated router signer hides this control and
overrides any saved reference without deleting it. Removing that override
allows the saved reference to take effect again.

The daemon compares the expected saved name, validates the installed
pair and saves the name and public certificate digest for later starts.
It checks both again before signing at startup. A missing or changed
pair leaves the router unaffiliated. Remove the stale reference before
enrolling a replacement certificate with the same name. An unreadable
reference or an ambiguous write disables edits for this run. Check the
next startup result before retrying. Neither endpoint accepts key
material, paths or certificate data.

`CONFIG` is read-only; `CONFIG-PREVIEW` plus ticket-only
`ADMIN CONFIG-APPLY` are the only configuration edit path and cover only the
four live runtime options. `CONFIG-SET` does not exist and is rejected as an
unknown command (error code 3), exactly like any other unrecognised command.
There is no generic configuration writer, no arbitrary option name and no
configuration-file mutation; restart-required options require editing the
daemon configuration and restarting.

On Unix the listener requests a backlog of four. One thread polls up to
eight authenticated clients. Each gets one input line or one write attempt
per round. A partial input line or a slow reader cannot monopolize the
socket while another application checks its route. Each connection keeps
its own review authority and at most one response frame. Dispatch remains
serial, so the time spent executing a request affects other clients.

The Unix transport closes idle clients and stalled responses after five
seconds. It also limits a connection to 4,096 requests and 30 minutes.
The listener stops accepting new peers while all slots are occupied.
These slot limits apply to the Unix socket. Windows uses a named pipe.

### Connections and netDb directories

`CONNECTIONS [limit]` returns only peers with at least one established
transport session. Each `connection` record has the same bounded fields as
`PEERS`: base64 router hash, session count, attempt count, transport bitmask,
high-bandwidth flag and active transport names. `connections.count` reports
the number returned. The snapshot is taken under the transport peer mutex and
contains no session objects.

`NETDB-ROUTERS [limit]` returns up to 200 bounded router records:
base64 hash, version, raw caps mask, floodfill flag, v4/v6 reachability,
timestamp and reachable flag. `NETDB-LEASESETS [limit]` returns the hash,
store type, encryption type, expiration, earliest lease date, validity and
expiry flags. Both use bounded container snapshots and never expose private
keys, addresses or raw records.

`SERVICES [limit]` returns a bounded inventory of configured client, server and
UDP tunnels, HTTP/SOCKS proxies and the SAM, BOB and I2CP servers. Each
`tunnel.service` row is `name|kind|running|localEndpoint|destination` (each
field capped and control characters replaced); `tunnel.service.count` reports
the number returned, and the protocol-server rows keep the
`service=kind|name|endpoint|destination|enabled` form. Only public b32/b33
labels are included: never private keys, listener objects or filesystem
paths. The snapshot is copied under the client-context locks; the `running`
flag is a snapshot and `ADMIN TUNNEL-START`/`TUNNEL-STOP` re-check the live
state before acting (`already-running`/`already-stopped` are reported instead
of a spurious action). The full `SERVICES` response (not the auxiliary
tunnel-only inventory) also returns additive bounded
`runtime.service=<id>|<running>|<configured>` rows for `sam`, `bob`,
`i2cp` and `i2pcontrol` plus `runtime.service.count`. `ADMIN SERVICE-SET`
changes only the current process state, never a configuration file:
`started`/`stopped`/`already-running`/`already-stopped` outcomes are
idempotent, failed starts leave the service stopped and authentication/TLS
validation remains mandatory. `NETDB` also carries the reseed status:
`netdb.reseed.phase` (`idle|running|succeeded|failed|disabled`),
`.enabled`, `.attempts`, `.succeeded`, `.last_attempt_ms`,
`.last_success_ms` and `.last_error` (a bounded, non-secret reason token).

In Services press `m` and enter a managed profile name to create or edit
a service. `TUNNEL-PROFILE` returns the canonical
[profile record](user-guide/tunnels.md#managed-services) or `new`.
For creation, use `new` and revision `0` in the record. The daemon
revalidates every field, name ownership and revision before saving.
No record carries private key bytes or supplies a path. External
services cannot be edited or replaced. Reload explicitly after saving.
Press `d` to retire a managed service. Confirm the reviewed record before
the daemon retires the profile and closes its connections. It keeps any
dedicated identity. A stale record cannot remove a new service of the
same name.

Services uses `TUNNEL-LIST` with offsets 0 through 65535, displaying
16 sorted entries per page. Use `[` and `]` for pages. Each response
has `offset`, `total`, auxiliary services and `tunnel.service` rows.
The seven fields are name, kind, running flag, local endpoint, public
server address label, generation ticket and control flag, separated
by pipes. An optional eighth field carries signer state. HTTP and
bidirectional HTTP servers send nine fields. The eighth is `online`
for an ordinary signer or `valid`, `soon`, `urgent` or `expired` for an
offline signer. The ninth is the cumulative number of POST/PUT
throttle decisions (HTTP 429), a decimal uint32 saturating at its
maximum. The TUI title shows the selected HTTP server’s count and
Android displays it in each HTTP service row. The count resets with
the policy instance. No origin,
request or URL is included. A shorter legacy row has no count.

Running TCP clients and proxies with idle thresholds also send nine
fields. Their eighth field uses the same signer vocabulary. Their
ninth is the effective pool demand, one of `active`, `reduced` or
`suspended`. No activity timestamp crosses the interface. Use the
service kind to distinguish these values from server counters.

A star marks a read-only service. For I2PSnark press Enter
to open transfer controls. Shared UDP control requires the entire
group of up to 16 servers on distinct nonzero ports. A partial set
is stale. Execution reports each result without group rollback.
A ticket is 32 lowercase hexadecimal characters and changes on replacement
or admitted action. A stale selection requires a new review. The previous
name-based commands remain available to legacy clients for TCP and Streamr.

In Services press `u` for the selected HTTP proxy or `U` for the main
proxy. Android offers the same choices under runtime administration.
Read `ADMIN HTTP-AGENT main` or issue the command with a proxy ticket.
The `agent.result` field contains `ticket|internal|external`.
Choose the `i2p` or `exit` route and one fixed profile. The TUI assigns
1–3 to I2P and 4–6 to exit requests in this order.

- `anonymous` substitutes a fixed anonymous identifier.
- `browser` substitutes a fixed generic browser identifier.
- `omit` removes the header.

A legacy `original` response indicates exposure of the actual browser
identifier. The editor cannot enable it. Changes require confirmation,
consume the current ticket and preserve the other route. The setting
lives on the listener and affects newly accepted connections. Existing
handlers retain their snapshot. Restart or listener replacement restores
the configured settings. A distinctive profile can identify you.
CONNECT strips the outer header regardless of profile. The proxy does
not edit headers inside TLS, and CONNECT-only listeners have no selector.

In Services press `g` for the selected HTTP server or HTTP proxy, or
`G` for the built-in HTTP proxy. Android offers both in runtime
administration. Read `ADMIN HTTP-GZIP main` or use the service ticket.
The `gzip.result` report is `ticket|enabled|plain|encoded`, with a
0/1 flag and two unsigned decimal byte counters for transformed bodies.
Counters are sampled independently. The report includes no URL or peer.
Confirm with `on:<ticket>` or `off:<ticket>`. The alias `main` cannot
change a setting. Successful changes consume the ticket and affect new
negotiations in memory. Compression can reveal content size. Leave it
disabled for sensitive data. Authenticated proxies and CONNECT-only
listeners do not offer this control. Refresh after `ok`, `failed`,
`accepted` or a missing reply before deciding whether to retry.

On a `tlsclient` or `tlsircclient` row, press `c` to inspect the local TLS
certificate. Escape closes the detail view. Android exposes the same
action in runtime administration. `TUNNEL-CERT` returns the public leaf
SHA-256 digest and a validity label only for that listener ticket.
`soon` means expiration within 30 days, `current` means outside that
warning period, and `invalid` means outside the validity window.

For a running listener, replace the fixed private files `tunnel.crt`
and `tunnel.key` before pressing `r` in the certificate view. Android
offers the same review. Check the service and new SHA-256 fingerprint
before confirming. The preview returns `listener.result` with a one-use
32-character review ticket followed by the 64-character public leaf
digest, both lowercase hex. Up to 16 reviews remain valid for 120 seconds.
Apply rereads the pair, checks the key and leaf validity and requires
the identical chain file and original listener context. A successful
exchange affects new admissions only. Existing sessions retain their
old context. Each configured listener requires its own review. The
reply is `ok`, `failed` or `accepted`. After a timeout, empty reply
or `accepted`, refresh and inspect the active leaf before retrying.


For a TCP, HTTP, bidirectional HTTP or IRC server, `c` uses that same
ticket-bound read to report `backend|off|idle` or
`backend|<system or private>|<result>`. Here `system` denotes the default
provider roots and `private` the configured CA bundle. The result is one
of `idle`, `setup`, `connect`, `timeout`, `handshake`, `trust`, `time`,
`identity` or `verified`. This is a snapshot of the last attempt across
all mapped ports. No network probe is sent.

Mark up to 64 services across pages with `b`, clear with `B`, then use
`+`, `-` or `R` for `start`, `stop` or `restart`. Android can keep each
page selection before navigation. Both clients group selected UDP servers
by public destination and request confirmation for each page of up to
16 tickets. Review the selected names with the arrow keys. Press `a` on
the last row of each page to review the full page in the development
terminal. Use Page Down to see all targets, then confirm. The client
compares the selected batch with its original tickets before submission.
Esc leaves unsent pages
untouched. No page is replayed automatically. An uncertain reply halts
the sequence and preserves earlier results. The admin queue serializes
each page with reload. Restart only acts on
active services. Inspect each result with the arrow keys. The `batch`
response gives one character per reviewed ticket in order. An `a`
indicates application, `s` a stale or ineligible entry, and `f` a
failure. A failed restart may leave its service stopped. If the wait
expires, `accepted` indicates unresolved work. An empty value indicates
no confirmed outcome. Refresh before retrying in either case.

On Status press `H` to preview a tunnel reload. The Services view shows
the proposed changes. Wait for the complete report. Browse with
Up/Down, close with Esc or press `a` to start the review. Read each
confirmation page with Page Down before answering. A preview returns
a positive ticket in `value`.
`TUNNEL-REPORT` returns the ticket, preview flag, offset, total and up
to 16 `item=change|name` rows. The configuration digest stays private.
A new preview or a reload supersedes the old one. Applying a ticket
consumes it and rechecks the input. After the operation the same
ticket identifies the results, including restored and failed services.
A stale or unavailable report is empty. A queued command can still run
after the reply deadline. Check state before issuing a new request.

### One request without a terminal

The [command-line client](user-guide/command-line.md) maps a fixed
vocabulary to the same requests. Each connection carries one operation.
It exposes selected counts, flags and enumerated values. The client
omits private inventory rows and never accepts an arbitrary frame.
It checks the protocol version in `STATE` and verifies page bounds,
row counts and revisions in torrent reports. A single transfer change
uses `TORRENT-BATCH` with one ID. Read the matching item outcome before
interpreting the batch result.

`SERVICES` uses repeated `service` records for its inventory. In a
`SERVICE-SET` reply, `service` is a single identifier. A successful
transition must match its requested service, state and outcome.
An earlier daemon that omits the identifier can leave the result
unknown. Check the current inventory before retrying. Peer tests and
SAM account reloads still need observation after scheduling.

### Administrative operations

Version 1 exposes a closed set of typed router-wide writes:

```
I2PDTUI/1 ADMIN TRANSIT ON
I2PDTUI/1 ADMIN TRANSIT OFF
I2PDTUI/1 ADMIN ONLINE ON
I2PDTUI/1 ADMIN ONLINE OFF
I2PDTUI/1 ADMIN LOG-REOPEN
I2PDTUI/1 ADMIN LOGLEVEL info
I2PDTUI/1 ADMIN RESEED
I2PDTUI/1 ADMIN SHUTDOWN GRACEFUL
I2PDTUI/1 ADMIN SHUTDOWN IMMEDIATE
I2PDTUI/1 ADMIN SHUTDOWN CANCEL
I2PDTUI/1 ADMIN RELOAD TUNNELS
I2PDTUI/1 ADMIN BANDWIDTH L
I2PDTUI/1 ADMIN SHARE 50
I2PDTUI/1 ADMIN ADDRESS-ADD site.i2p <full-base64-destination>
I2PDTUI/1 ADMIN ADDRESS-REPLACE site.i2p <full-base64-destination>
I2PDTUI/1 ADMIN ADDRESS-REMOVE site.i2p
I2PDTUI/1 ADMIN ADDRESS-BLOCK *spam*.i2p
I2PDTUI/1 ADMIN ADDRESS-UNBLOCK *spam*.i2p
I2PDTUI/1 ADMIN ADDRESS-SUB-ADD http://reg.i2p/hosts.txt
I2PDTUI/1 ADMIN ADDRESS-SUB-REMOVE http://reg.i2p/hosts.txt
I2PDTUI/1 ADMIN NETDB-BAN <base64-router-hash>
I2PDTUI/1 ADMIN NETDB-UNBAN <base64-router-hash>
I2PDTUI/1 ADMIN TUNNEL-START site
I2PDTUI/1 ADMIN TUNNEL-STOP site
I2PDTUI/1 ADMIN SERVICE-SET sam ON
I2PDTUI/1 ADMIN SERVICE-SET i2pcontrol OFF
I2PDTUI/1 ADMIN SYBIL-RUN
I2PDTUI/1 ADMIN SYBIL-RUN ALL
```

`ADDRESS-ADD` never re-points an existing name: it answers
`outcome=exists` and leaves the entry untouched. Re-pointing requires the
explicit `ADDRESS-REPLACE` verb, so a typo or a compromised local client cannot
silently redirect a curated name. Tunnel start/stop accept a configured
service name (printable, at most 64 bytes, no spaces) and answer an
`outcome=started|stopped|already-running|already-stopped|unknown` token; a
`running=0|1` field reports the post-action state. `ADMIN RESEED` never blocks
the administrative thread: it returns `started|already-running|disabled` and
the phase/last error are read from the next `NETDB` snapshot.

`ADDRESSBOOK [limit]` returns bounded `address.count` and
`address=name|b32-or-b33|blinded` rows. `ADDRESSBOOK-BLOCKED [limit]` returns
`blocked.count` and `blocked=<name-or-pattern>` rows from the deleted-host
tombstone file. `ADDRESSBOOK-SUBSCRIPTIONS [limit]` returns
`subscription.count` and `subscription=<url>` rows (at most 16). Address
mutations accept only a Java-compatible `.i2p` label and a full base64
identity; block/unblock accept a bounded `.i2p` name or `*` wildcard. They
never accept a path, key filename or subscription URL. Only
`ADDRESS-SUB-ADD`/`ADDRESS-SUB-REMOVE` take a URL: a single `http`/`https`
token of at most 512 bytes with no userinfo, fragment or whitespace, validated
again by the address book and written to `subscriptions.txt` atomically.

`ADDRESS-CONFLICTS [limit]` returns the bounded merge-conflict snapshot
(default/max 200): `revision`, `conflict.count`, `conflict.truncated=0|1` and
`conflict=<name>|<offered-b32>|<current-b32-or->|<offered-source-or->|
<current-source-or->` rows. Source fields are sanitized subscription host
labels, never URLs, credentials or HTML. Resolution takes only the captured
nonzero revision, safe `.i2p` name and canonical 52-character lowercase base32
offered label: `ADMIN ADDRESS-CONFLICT-ADOPT` replaces the current binding
through the shared replace authority (refusing entries with unselected
alternatives) and removes the row; `ADMIN ADDRESS-CONFLICT-KEEP` removes only
the offered conflict row without touching the binding or tombstones. Stale
revisions and wrong/missing rows are refused without writes. The Android
address-book screen exposes the same revision-fenced snapshot and confirmed
adopt/keep actions through its closed review allowlist; it sends only the
captured revision, host name and offered base32 label.

`BLOCKLIST [limit]` returns the startup blocklist counters
(`blocklist.loaded`, `blocklist.ipv4`, `blocklist.ipv6`, `blocklist.hashes`)
and `blocklist.runtime` plus bounded `blocklist.banned=<base64-hash>` rows.
`ADMIN NETDB-BAN`/`NETDB-UNBAN` edit only the in-memory runtime set (1024
entries, cleared on restart); they never rewrite the blocklist file. The
startup blocklist is read once before netDb loads cached RouterInfos.

`SYBIL [limit]` returns a bounded read-only view of the last bounded
Sybil analysis report: availability/enabled/running/report status,
generation, timing, analyzed/floodfill/scored/over-threshold counts,
threshold and at most `limit` (default and maximum 200) rows
`sybil.entry=<base64-hash>|<points>|<plain-reason...>`. Reasons are
sanitized plain text with no HTML/anchors; no private destination data,
address list or hostname is returned. `ADMIN SYBIL-RUN [ALL]` queues one
single-flight analysis (ALL overrides the configured floodfill-only mode
for that run); disabled/unavailable configurations return a failed typed
result without writing any file. Optional timed bans (default disabled;
`sybil.enableblocking`) use separate memory-only bounded sets for router
hashes (512 entries, checked by `IsRuntimeRouterBanned`) and exact literal
addresses (1024 IPv4/256 IPv6, combined into transport and netDb address
checks), and never modify the operator blocklist or resolve hosts. Report
reasons include profile first-heard/lookup-failure text but never expose
address lists, hostnames or raw operands. `ADMIN SERVICE-SET` accepts only the
four lowercase service identifiers and exact `ON`/`OFF`; all other
tokens/trailing arguments are rejected.

`IDENTITY-ART router` and `IDENTITY-ART service <ticket>` are read-only
visual-aid requests. A service is resolved only from the live 32-character
lowercase-hex opaque ticket emitted by the tunnel inventory; arbitrary
base32/base64 identities, destinations, keys and malformed operands are
rejected without echo. The daemon renders native SHA-256 RandomArt and returns
strict LF-terminated fields `art.subject=router|service`, canonical
`art.identity` (44-char I2P base64 router hash or 52-char lowercase base32
destination), `art.count=11` and `art.line.0`..`art.line.10`, each line
exactly 19 printable ASCII columns, total payload at most 8 KiB. TUI Status
`i` and public-server Services `p` present the fixed block without wrapping
or split lines (21 columns including the two-column prefix; narrow or short
terminals show a localized fallback). The full identity remains visible and
the UI states that RandomArt is a visual aid, not identity proof. The TUI
never executes SVG or renders an Identicon approximation.

`IDENTITY-ICON router` and `IDENTITY-ICON service <ticket>` use the same
ticket-only subject resolution and canonical identity checks. The response
is strict LF-terminated: `icon.subject`, canonical `icon.identity`,
`icon.size` (16..512; daemon emits 128), lowercase 6-hex `icon.foreground`,
`icon.background`, `icon.stroke=0|1` plus `icon.strokecolor` exactly when
stroke is 1, and `icon.patch.0`..`icon.patch.8` with
`type,rotation,invert,stroked,vertexCount,x:y,...` quarter-grid coordinates
(0..4). All fields are validated all-or-nothing with an 8 KiB payload cap.
Native `JavaArraysHashCode`/`DescribeIdenticon`/`DescribeIdenticonPatch`
derive the geometry; Android draws it with a local Canvas view and never
executes SVG or HTML. The prompt-ticket and protocol parser reject arbitrary
hashes, destinations, keys and malformed operands without echo.

An accepted ban request may still be queued. A successful ban starts
retirement on the transport executors. Read `NETDB-BAN-STATUS` for
the current ban. Its reply is `none` without a ticket, otherwise
`ticket|phase|closed|admitted`. The phase is `pending`, `closed` or
`failed`. Only `closed` confirms all observed sessions have retired.
NTCP2 closes the socket and SSU2 removes the session while keeping
the shared UDP socket. A new rejected connection can add pending
work. Removing the ban retires the ticket. A later ban on that
router receives a different ticket within this daemon lifetime.
The terminal refreshes the last requested ban on the NetDb tab.
On Android, refresh the administration view or check a hash in
the ban dialog. Status replies contain no router identifiers.

Removing an address persists an exact tombstone and subscription merges skip
matching names; an explicit add clears matching patterns.

The fixed command queue is owned by the daemon, not the IPC thread. A request
is validated and copied into a fixed-capacity slot (eight slots); the daemon
thread executes it and returns a typed payload containing `admin`, `result`
(`ok`/`accepted`/`error`), `code`, `value`, and `message`. A command that is
still running after the bounded wait is reported as `accepted`; further
submissions are rejected as queue-full when every slot is occupied.

An `OK` frame means the daemon sent a response. To show a completed
write, check the operation, a single `result=ok` and its matching
`code=ok`. A queued request may still take effect. Refresh the relevant
view before retrying. An unexpected action, truncated message, repeated
field, unknown key or a field belonging to another administrative verb
leaves the outcome unknown; this stricter receipt check applies to
accepted and error replies as well as completed ones. Terminal
`outcome` values are accepted only for the closed set of actions that
emit them. A torrent write uses `tunnel` and `result` instead of `admin`
and `code`. Read-only pages carry separate section and revision fields.
Command receipts have at most 32 fields.

`ADMIN ONLINE` calls `Transports::SetOnline` and reports the applied state; it does not stop the router or the IPC service. `ADMIN LOG-REOPEN` reopens the daemon log sink and reports success. `ADMIN TRANSIT` updates the atomic `RouterContext` acceptance flag only. It
does not create, tear down or modify existing tunnels. `ADMIN LOGLEVEL` updates
the logger's atomic minimum level; valid values are `none`, `critical`,
`error`, `warn`, `info` and `debug`. `ADMIN RESEED` starts the owned,
single-flight NetDb reseed job and returns immediately; the per-host
handshake/read deadlines and the shutdown cancellation are owned by NetDb. `ADMIN SHUTDOWN` uses the daemon's graceful/immediate
shutdown paths; immediate shutdown requires a separate typed confirmation in
the TUI. `ADMIN RELOAD TUNNELS` reuses the client tunnel reload path. Bandwidth
accepts only the one-letter classes `K/L/M/N/O/P/X`; share accepts `0..100`.

None of these commands writes the configuration file, opens or writes an
arbitrary filesystem path, runs a shell string, or exposes a generic option
name. The only URL operands are the bounded `http(s)` subscription values of
`ADDRESS-SUB-ADD`/`ADDRESS-SUB-REMOVE` (at most 512 bytes, validated again by
the address book). The `16-byte` administrative argument limit applies only to
the `ADMIN LOGLEVEL` token; other typed `ADMIN` operands use the destination,
profile, service-name, hash and subscription limits above. Changes last for
the current router process and are reported by the next `STATE`/`CONFIG`
snapshot. Arguments are validated before dispatch and trailing tokens are
rejected.

## Data exposed

The status view separates file health from record counts. `log.dropped`
counts full-queue rejections. `log.local.dropped` includes those losses
and other local failures. On systems with a log worker, a failed submission
or a missing acknowledgment is a separate observation. Avoid adding the
counters together. See [log privacy and recovery](security/privacy.md).

- Public router identity hash, version, caps, net ID, uptime, floodfill flag.
- IPv4/IPv6 status, testing/error flags, NTCP2/SSU2 bind state.
- Bandwidth and total transferred bytes.
- Peer count, connected-peer count and a bounded peer snapshot (hash,
  sessions, attempts, active transport names, high bandwidth).
- A bounded connected-peer snapshot for the Connections view.
- A bounded client-service inventory (`SERVICES`) without keys or paths.
- Tunnel IDs, direction, state, hop count and creation time (bounded).
- netDb router/floodfill/LeaseSet counts, reseed activity, bounded router and
  LeaseSet directories, and a separate local-destination (b32) snapshot.
- A typed, allowlisted configuration snapshot (`CONFIG`) with router,
  transport, service and persistence switches and a per-option live or
  restart-required action. No secrets or paths. `CONFIG-PREVIEW` returns a
  validated proposal and, for live options, a one-time ticket.
- Recent log records with sequence, timestamp, level and sanitized text, plus
  the current daemon log threshold.
- Bounded, read-only clock diagnostics from `GetClockStatus()`:
  `clock.synchronized` (`1` when an accepted system/peer consensus or an
  explicit relative adjustment established an offset, `0` for the unknown
  initial state), `clock.applied_ms` and `clock.target_ms` (signed decimal
  offsets clamped to `-259200000..259200000`, zero when unsynchronized),
  `clock.consensus` (`1` only when a monotonic consensus timestamp exists
  and is not in the future) and `clock.consensus_age_s` (saturated unsigned
  age in seconds, `0..345600`, zero when `clock.consensus` is `0`). The
  fields never contain NTP server names, addresses, credentials or keys,
  and they never authorize routing, trust, floodfill or tunnel decisions.
  Missing or malformed fields are treated as unknown/unsynchronized.

Not exposed: private keys, NTCP2/SSU2 static keys, ratchet session state,
introducer tags, destination private keys, or any data that the TUI does not
need. `router.hash` is the public IdentHash.

## Checking an application route

`APP-ROUTE` compares a loopback listener with a proposed profile. It
matches only a running, single-destination `client` for mail or a filtered
`ircclient` for IRC. Listener TLS needs a TLS client and is excluded here.
The local port is 1024 through 65535. The streaming port is 0 through
65535. Zero matches only zero. Names must be lowercase ASCII I2P names
or canonical 52-digit base32 addresses with the `.b32.i2p` suffix.

The response body is `unavailable` or a 32-character lowercase hexadecimal
generation identifier. Compare the results before and after connecting,
before sending application data. A successful rebind gets a fresh ID.
This operation never resolves the name, opens a tunnel, returns a list
of destinations or supplies an administrative ticket. It checks local
configuration. It cannot authenticate an address book entry, the remote
server or another application under the same OS identity.

## Security properties

1. **Filesystem permissions.** Use a directory protected against untrusted
   renames. The daemon sets mode 0600 after binding. It probes an existing,
   singly linked socket of the same user and requires connection refusal
   before cleanup. Cleanup rechecks the device and inode. This sequence
   still depends on the directory's permissions.
2. **Peer credentials.** Both sides require the same effective UID.
   [Linux](https://man7.org/linux/man-pages/man7/unix.7.html) supplies
   `SO_PEERCRED`. [NetBSD](https://man.netbsd.org/unix.4) supplies
   `LOCAL_PEEREID`. OpenBSD, FreeBSD and macOS use
   [getpeereid](https://man.openbsd.org/getpeereid.3). A failed or
   unavailable query prevents the connection.
3. **Bounded parsing.** Header length, payload length, request length and
   numeric arguments are validated before allocation or dispatch. Response
   sizes above the limit produce an error rather than a truncated snapshot.
4. **Bounded administrative operations.** Router snapshots are read-only,
   including the `CONFIG` allowlist, which contains no keys, credentials,
   paths, URLs or generic option access. Live configuration requires a
   previewed one-time CSPRNG ticket bound to the exact key, value, observed
   runtime state, config revision and admin generation; it maps only to the
   four existing typed live handlers and never writes configuration files or
   the option map. Torrent operations (start, stop,
   reannounce, remove, add) are explicit, allowlisted protocol commands; they
   are mediated by the torrents tunnel's service thread and never execute
   shell commands or expose arbitrary file paths. Router-wide writes are the
   closed `ADMIN` set above; each is a typed enum/range, not a generic option
   name. The IPC thread only submits to the daemon-owned fixed queue and waits
   boundedly; reseed, reload, shutdown, bandwidth, share, transit and logger
   updates execute on the daemon thread. No command performs arbitrary
   configuration writes, accepts an arbitrary/generic path or URL, or runs
   unbounded work on the IPC thread. Any future command must remain
   operation-specific and validate its complete input.
5. **Terminal safety.** Log control characters are flattened in the log ring;
   the protocol also escapes newlines/backslashes. The TUI prints with
   `addnstr`, never as a format string.
6. **No privilege inheritance assumption.** The TUI is not launched by the
   daemon. `pledge`/`unveil` restrictions of the parent are not used as a
   security boundary for the child; the socket itself is the boundary.

The Windows transport replaces the socket/peer-credential layer with a local
named pipe and an explicit DACL. It keeps the same bounded parser and snapshot
code, but its ACLs and cross-user rejection are pending runtime validation.

## UI behavior

On Status, press `D` to change the optional group order. Use uppercase
letters once each, omit unwanted groups and enter `0` to reset. For example,
`TP` shows tunnels before peers. The default `RBPTLC` shows router identity,
bandwidth, peers, tunnels, logging and clock. The same order can be supplied
at startup with `--dashboard=TP` on either desktop backend. Edits last until
the client exits. Signing and network health remain outside the selection.
This changes only local presentation and issues no administrative request.

Android's dashboard stores the order and visibility of individual metric
cards in private UI preferences. Choose **Customize metrics** to show,
hide, move or reset cards. A change to the set of available metrics drops
retired identifiers and appends new cards. Alerts and controls are separate
from the editable cards.

- Views: Status, Peers, Tunnels, Torrents, NetDb, Logs, Services, Help,
  Destinations, Config, Connections; `0` selects Connections, `v` selects
  Services and `1`-`9` keep the original order.
- Keys: `1`-`9`, `v`, `0` (Connections), `Tab`, arrows, `?`, `r`, `q`. The
  original `1`-`9` mappings are unchanged; Connections is `0` and Services is
  `v`. All eleven views are reachable by cycling with `Tab` or the arrow keys.
  Narrow terminals show the active view in the header instead of truncated tab
  labels.
- Status G cycles the live chart and 60, 300 and 3600 second windows.
  Status J toggles operational counters. Queue rows 0 through 3 are
  netDb, tunnel messages, transit builds and logging. Each reports
  depth, capacity, high water mark, rejections, oldest age, previous
  batch wait, time without progress (milliseconds) and dequeued count.
  The stalled bit needs ten seconds of age and no dequeue for ten
  seconds. A missing row indicates contention. Counters do not include
  work already handed to a consumer. This does not detect every hang.
  Bootstrap phases 0 through 5 mean idle, loading, fetching, ready,
  degraded and stopped. Boolean fields use 1 for true. An absent
  listener has no row. TLS validity applies only when TLS is enabled.
- Status: Up/Down/PgUp/PgDn scroll the fixed fields; Home/End jump to the
  first/last field. Clock synchronization, applied/target offset and
  consensus age are read-only status rows; an unknown or malformed
  snapshot is shown as unknown/not synchronized. `t` opens a typed
  confirmation and toggles transit acceptance;
  `e` confirms a NetDb reseed, `H` reloads tunnels, `s`/`S` begin graceful or
  immediate shutdown, `c` cancels a pending graceful drain, and `b`/`%` set the
  bandwidth class/share ratio. The view includes a 60-sample bandwidth history,
  transport state, 1/15-second rates, tunnel queues, creation success and netDb
  counters.
- Connections: bounded table of established transport sessions, sorted by
  session count; `t` also toggles transit acceptance.
- NetDb: `n` switches between the bounded router and LeaseSet directories;
  Up/Down/PgUp/PgDn/Home/End scroll the selected directory.
- Logs: `/` filters records by text, `c` clears the filter, `l` cycles the
  local display threshold and `L` cycles the daemon log level over secure IPC.
  A daemon uptime decrease (router restart) clears the local log cursors so the
  view resumes streaming instead of waiting forever for a reset sequence.
- Refresh: state every 2 s; active peer/connection/tunnel/netDb/destination/
  service/config view every 2 s; netDb directories every 5 s; logs every 1 s
  while visible. The Destinations view rotates one address-book auxiliary
  request per 6 s instead of issuing four blocking requests in one tick.
  Requests are synchronous with bounded 3 s send/receive deadlines; `getch`
  uses a 200 ms timeout. A slow daemon can therefore delay a tick, but never
  unboundedly, and a disconnected client keeps the last snapshot marked
  `[stale]`. Server connections are recycled after 30 minutes and reconnect
  automatically.
- Destinations is a dedicated bounded view of the local client b32 addresses,
  address-book entries and blocked patterns; it does not share the NetDb panel.
  `a`/`d` add/replace or remove an address; `b`/`u` block or unblock a
  subscription name or wildcard.
- `q` quits from the table views; inside a torrent detail it returns to the
  table (Esc also returns), so a detail view cannot be mistaken for the quit
  key. The Windows console handler stops the UI on Ctrl-C/Break, close, logoff
  or shutdown and restores the alternate screen through the normal path.
- Services is a bounded list of configured client/server tunnels, proxies and
  local protocol servers; `v` opens it and Up/Down/PgUp/PgDn scroll it.
- Config is a table of the allowlisted snapshot, with the option name,
  declared type/action and value. Up/Down and PgUp/PgDn scroll it and Home/End
  jump to the ends. Enter or `e` on a `live` row prompts for a new value,
  sends `CONFIG-PREVIEW`, displays the current/proposed value and asks for
  `[y/N]` confirmation before `ADMIN CONFIG-APPLY`. Restart-required rows
  refuse the edit with a clear status message. Editing is runtime-only and
  never writes `i2pd.conf`.
- If the terminal is below the minimum drawable size, input prompts are
  suspended rather than committed invisibly; Esc cancels and resizing restores
  the normal view.
- Connection failure is shown in the footer; reconnect is retried every 2 s.
- `SIGWINCH` sets a flag and redraws; `SIGINT`/`SIGTERM` exit cleanly. The
  router is not signalled when the TUI exits.

## Theme and terminal capabilities

`tui/Theme.h` resolves semantic roles and allocates colour pairs through the
abstract `terminal::` wrappers.  Views ask for a semantic role and never name a
raw `COLOR_*` constant.  `tui/Terminal.h` defines the platform-neutral colour
constants; only `tui/TerminalUnix.cpp` calls ncursesw `start_color()`,
`use_default_colors()`, `init_pair()` or `init_extended_pair()`, while
`tui/TerminalWin32.cpp` owns the equivalent virtual-terminal output.
`tui/Theme.h` is header-only, so the explicit CMake target source list does not
change.  The text identity is the lowercase word `openi2pd`. `tui/Branding.h`
embeds plain-text marks that match `assets/branding/terminal/*.txt` (the
canonical files end with a newline; the embedded literals omit it); the
About/identity panel uses them with an ASCII fallback. No bitmap/vector mark or
external font is rendered in a terminal.

The palette source is `assets/branding/colors.md`; machine-readable exports
live in `assets/branding/colors/palette.json`,
`assets/branding/colors/palette.css` and
`assets/branding/design-tokens.json`. The TUI uses the semantic tokens rather
than the sampled logo accents, because the sampled teal/blue do not meet
normal-text contrast on a light surface. The mapping is documented in the
[design system](design/DESIGN-SYSTEM.md#tui-themes-and-terminal-capabilities)
and [brand guidelines](design/BRAND-GUIDELINES.md#terminal-and-tui-rules).
Optional text marks in `assets/branding/terminal/` have ASCII and Unicode
variants; the TUI identity remains the lowercase `openi2pd` token with no
bitmap logo or external font requirement.

| Role | Foreground | Background | Emphasis |
|---|---|---|---|
| `HeaderBar` | `on-surface` | `surface-variant` | — |
| `Title` | `on-surface` | `surface-variant` | bold |
| `StatusBar` | `on-surface-variant` | `surface-variant` | — |
| `SelectedRow` | `on-primary-container` | `selected` | bold |
| `SelectedTab` | `on-primary-container` | `primary-container` | bold |
| `Focus` | `on-secondary` | `focus` | bold |
| `Selection` | `on-primary-container` | `selected` | bold |
| `PanelBorder` | `outline` | terminal default | — |
| `Primary` | `primary` | terminal default | bold |
| `Secondary` | `secondary` | terminal default | bold |
| `Success` | `success` | terminal default | bold |
| `Warning` | `warning` | terminal default | bold |
| `Error` | `error` | terminal default | bold |
| `Disabled` | `disabled` | terminal default | dim |
| `Muted` | `on-surface-variant` | terminal default | dim |
| `TorrentProgress` | `success` | terminal default | bold |
| `TorrentDownload` | `primary` | terminal default | bold |
| `TorrentUpload` | `secondary` | terminal default | — |
| `LogDebug` | `on-surface-variant` | terminal default | dim |
| `LogInfo` | terminal default | terminal default | — |
| `LogWarning` | `warning` | terminal default | bold |
| `LogError` | `error` | terminal default | bold |
| `LogCritical` | `background` (dark) / `on-primary` (light) | `error` | bold |

`Focus` and `Selection` are explicit roles; `Focus` uses the canonical
`focus` and `on-secondary` tokens rather than silently reusing the selected
row or tab.  Status aliases share their base entries: `Background=LogInfo`,
`Surface=StatusBar`, `Elevated=HeaderBar`, `Border=PanelBorder`,
`Accent=Primary`, `Text=LogInfo`, `SecondaryText=Muted`,
`Information=Secondary`, `Upload=TorrentUpload`, `Download=TorrentDownload`,
`Connecting=Warning`, `Connected=Success`, `Disconnected=Error`,
`Degraded=Warning`, `Synchronizing=Primary`, `NormalMode=Secondary`,
`InsertMode=Success`, `VisualMode=SelectedTab`, `CommandMode=Warning`,
`Verified=Success`, `Encrypted=Primary` and `Unverified=Warning`.

`PanelBorder` is used for the navigation-rail separator and the split details
panel border when the `borders` preference is enabled; the characters are
ASCII `|` or Unicode `│`. Other views do not draw complete panel frames.
Light and dark token sets are selected by the explicit `light`/`dark` theme
preference or with a `COLORFGBG` heuristic (falling back to dark when it is
absent or unparsable). The `terminal` theme opts into terminal default colors
when `use_default_colors()` succeeds. Unless overridden by `mono` or
`NO_COLOR`, the `contrast` theme allocates explicit high-contrast pairs with
bold, underline and reverse cues and no dim attributes; `NO_COLOR` still
preserves those text cues. `mono` or any non-empty `NO_COLOR` bypasses color
probing and uses monochrome attributes. A light terminal that does not export
`COLORFGBG` can set it explicitly, for example `COLORFGBG='0;15'`. Bars and
selected rows always have an explicit foreground/background pair, so they
stay readable even when the heuristic is wrong. In monochrome, errors add
underlining to bold so warning and error rows remain distinguishable.

### Fallback order

| Capability | Detection | Rendering |
|---|---|---|
| Direct colour / truecolor | Unix: extended colour functions and `COLORS >= 0x1000000`. Windows: `COLORTERM=truecolor`/`24bit` or `WT_SESSION` with VT output | RGB pairs through `init_extended_pair()`; falls back to 256 colours and then ANSI if pair setup is unavailable |
| 256 colours | `COLORS >= 256` | nearest xterm 6×6×6 cube or grey-ramp entry |
| 16 colours | `COLORS >= 16` | ANSI 0–15, bright variants where useful |
| 8 colours | `COLORS >= 8` | ANSI 0–7 |
| Monochrome | no colour support, `start_color()` failure, or `COLORS < 8` | reverse, bold, underline and dim only |

The 8/16-colour modes use standard ANSI approximations rather than exact brand
hex values; the 256-colour mode selects the nearest xterm cube or grey-ramp
entry.  This keeps the TUI readable on terminals that cannot represent the
brand palette exactly.  The ANSI fallbacks are:

- header/status: white on blue;
- selected row/tab: black on cyan (8 colours) or bright cyan (16 colours);
- primary: cyan (dark) or bright blue (light);
- secondary: bright blue (dark) or cyan (light);
- success/progress: green;
- warning: yellow; error: red;
- download: cyan/blue; upload: blue/magenta;
- muted/disabled: dim white (dark) or dim black (light);
- critical: white on red.

Additional safety rules:

- `use_default_colors()` is attempted after `start_color()`.  `-1`
  foreground/background is used only when it returned `OK` and either the
  background is known or the `terminal` preference explicitly opts in;
  `contrast` never uses default colors.  Otherwise the theme uses an explicit
  black/white pair selected from the background hint.  A fallback to
  monochrome clears the default-color flag.
- Colour pairs are allocated from 1 up to `min(COLOR_PAIRS - 1, 63)`.  A role
  that cannot obtain a pair falls back to its monochrome attributes, so a
  restricted terminal loses colour but not legibility.
- If direct-colour pair initialisation fails, the theme falls back to the
  256-colour, 16-colour, 8-colour and then monochrome strategies.  RGB-packed
  indices are not valid 256-colour palette entries.  A build without
  `NCURSES_EXT_COLORS`/`NCURSES_EXT_FUNCS`, or a Windows console without a
  truecolor hint, never selects direct colour.
- `init_extended_color()` is not used to redefine palette slots.  Redefining
  slots would mutate the user's terminal palette; truecolor output uses
  ncurses direct-colour indices instead.  This keeps the no-raw-ANSI rule and
  avoids leaving the terminal in a modified colour state after `endwin()`.
- `TerminalUnix.cpp` calls `init_extended_pair()` only with ncurses 6.1
  or newer and both `NCURSES_EXT_COLORS` and `NCURSES_EXT_FUNCS`.
  Earlier headers may advertise extensions without declaring this function.
  The theme falls back to the available palette. The TUI leaves escape
  sequences to ncursesw.

### Validation checklist

Static checks (can be run without a terminal):

- `git diff --check`.
- Search `tui/` for `\033`, `\x1b`, `printf`-style colour strings, ad-hoc
  `init_pair()` calls and raw `COLOR_*` uses outside `tui/Terminal.h`,
  `tui/TerminalUnix.cpp`, `tui/TerminalWin32.cpp` and `tui/Theme.h`.
- Confirm `tui/Theme.h` includes `Terminal.h` rather than `<ncurses.h>` and
  that only `tui/TerminalUnix.cpp` makes guarded ncursesw colour calls.
- Check `tests/test-tui-terminal.cpp` for the `Focus`/`Selection` role matrix,
  deterministic `Theme::Init` capability/NO_COLOR/`contrast`/`mono`/
  `terminal` cases, exact `Branding.h` mark literals and widths,
  grapheme-cluster width/truncation and bracketed-paste capability cases.
- Compile `i2pd-tui` against ncursesw on Linux and OpenBSD (not run in this
  static edit).

Dynamic checks (not run in this environment):

- `TERM=vt100` / a monochrome terminfo: header, selected row and tabs remain
  distinguishable by reverse/bold; log levels remain readable.
- `TERM=xterm` (8 colours): distinguish primary/secondary, success, warning,
  error, progress, download and upload rows.
- `TERM=xterm-16color` and `TERM=xterm-256color`: check selected row/tab and
  log colours against the terminal background.
- `TERM=xterm-direct` on a direct-colour terminal: confirm truecolor is used
  and that a failed pair initialisation falls back to 8-colour ANSI.
- `COLORFGBG=0;15` (light) and `COLORFGBG=15;0` (dark), then unset it: confirm
  the light/dark token choice and explicit bar backgrounds.
- Cycle log levels with `l`, select torrent rows, open torrent details, resize
  the terminal and reconnect the daemon.
- Run with a default-colour-less terminal description to exercise the explicit
  black/white fallback, if one is available locally.

No live TUI session or visual comparison has been executed for this change.

## Known limitations

- Tunnel/router status fields are read through existing accessors that are not
  all atomic. TSan validation is pending; see `security/README.md`.
- Version 1 has the closed typed administrative set described above, executed
  through a fixed daemon-owned queue. Floodfill changes, arbitrary configuration
  writing, arbitrary/generic path or URL operations and generic command
  execution remain intentionally unavailable. Toggling transit does not modify
  existing tunnels.
- `CONFIG` is a read-only snapshot. Only `bandwidth`, `share`, `notransit`
  and `loglevel` can be changed live through a previewed one-time ticket;
  restart-required options, credential/path/URL options and generic
  configuration editing require editing the daemon configuration and
  restarting. `CONFIG-SET` remains intentionally unavailable.
- No authentication beyond same-UID filesystem access. A same-UID process can
  already read the router's private keys, so a stronger local secret would not
  add a meaningful boundary.

## Validation

`tests/test-tui-protocol.cpp` covers request/response parsing, version
rejection, numeric bounds, field escaping, framing, inclusive size limits,
payload round-tripping, the `CONFIG` request/allowlist bounds and actions,
`CONFIG-PREVIEW` key/value grammar, ticket-only `ADMIN CONFIG-APPLY`, the
`CONNECTIONS`/`NETDB-*` limits and strict `ADMIN` validation for transit,
loglevel, reseed, shutdown, tunnel reload, bandwidth, share and bounded
address-book mutations. It also checks that `CONFIG-SET` and key/value
`CONFIG-APPLY` remain rejected as unknown commands and that the largest
`config.option.N` field name fits the wire field-name limit.
`tests/test-tui-terminal.cpp` exercises the `Theme::Init` capability seam,
unset/empty/non-empty `NO_COLOR`, `contrast` light/dark pair polarity and text
cues, `mono`/`terminal`/`compact` preferences, direct/256/16/8/monochrome
degradation, pair-allocation failure, and exact `Branding.h` mark literals and
dimensions. These are prepared test sources; no live terminal run is claimed.
`tests/test-tui-live-config.cpp` exercises snapshot actions, preview
validation, ticket expiry/replay/generation/revision/observed-value checks,
no-op outcomes and exact delegation to the four live handlers with a fake
executor; no configuration file is opened or written.
`tests/test-tui-ipc-regression.cpp` dispatches the bounded directory and
service views, the typed admin queue and an atomic daemon log-level update over
the real local socket; it also checks that an accepted-but-timed-out command is
still executed and that a remote error code is preserved.
`tests/test-tui-win32-pipe.cpp` (Windows only) covers
the named-pipe/DACL primitives, not console rendering. Both are registered with
CTest; no live Windows TUI session or cross-user ACL test has been executed in
this environment. See [TUI on Windows](TUI-WINDOWS.md#verification).

## Localization

The TUI renders English source text through the process-local `i2p::i18n`
catalog (`--lang`, configuration `lang`, or `LC_ALL`/`LC_MESSAGES`/`LANG`, with
English fallback). Spanish, Russian and Simplified Chinese ship as complete
catalogs.

- `SetStatus` and `BeginPrompt` translate at their boundary. `PutLine` only
  matches an exact whole line and never sees the `"> "`/`"! "` status prefix,
  so a status catalog entry depends on the boundary lookup.
- Wire tokens stay English: IPC verbs, field names, torrent/lease-set status,
  peer flags, log levels, transport names and config keys. Torrent status is
  mapped for display only by `TorrentStatusText`.
- Labels are fitted with `DisplayWidth` (wcwidth columns) and wrapped with
  `WrapUtf8`; the status/NetDb label column is 26 cells. A longer translation
  is truncated deliberately rather than shifting the value column.
- Confirmation prompts advertise `[s/N]`/`[д/Н]`; `IsAffirmative` accepts
  `y/yes/s/sí/д/да`.
- Counts use `ntr` keyed by the English plural form; the catalogs provide the
  two Spanish, three Russian and one Chinese forms.
- The TUI Help bodies are localized through `tr()` and wrapped with `WrapUtf8`;
  the `i2pd-tui --help` descriptions use the same catalog (option syntax tokens
  stay literal). The daemon `i2pd --help` Boost option prose remains English
  until it is harvested and wrapped for multibyte text (`I18N-007`).

## See also

- [ipc](torrent/ipc.md)
- [service management](service-management.md)
- [ipc protocol](security/ipc-protocol.md)
- [TUI WINDOWS](TUI-WINDOWS.md)

## Admin queue stop semantics

`SubmitAdminCommand` waits until the command publishes its result, the queue
retires the slot, or the queue reports that it is stopping. A stop releases a
waiting caller with `Unavailable`; a command that was still queued is dropped
and is never reported as accepted. A command the executor already took still
runs to its own bounded completion, and a plain timeout keeps the "accepted;
still running" result. `StartAdminCommandQueue`/`StopAdminCommandQueue` and
the local `Server::Start`/`Stop` are single-owner and restartable; a repeated
start does not bind a second listener and a repeated stop is harmless.

## Progress flags

The status fields `progress.late`, `progress.stalled` and
`progress.unavailable` are separate bit masks. Bits 0 through 6
refer to the transport dispatcher, SAM, I2CP, netDb, tunnel messages,
transit builds and logging respectively. The observer polls every two
seconds, with at most one outstanding receipt per dispatcher. Ten
seconds (15 for queue consumers) is late and 30 seconds is stalled.
A long observer pause resets the grace interval. A missed queue
snapshot is unavailable. These local observations measure neither
connectivity nor service quality. No automatic restart follows.

## Address review and selection

`ADDRESS-PENDING` returns up to 32 signed change summaries as
`change=id|action|name|previousName|affected|expires` with epoch seconds.
Use `ADMIN ADDRESS-APPROVE id` or `ADMIN ADDRESS-REJECT id` with the exact
32 lowercase hex digits. Approval checks expiry and revalidates the
affected entries under the book lock. Refresh after a conflict.

`ADDRESS-CHOICES name` returns up to eight `choice` fields with the primary
first. Use `ADMIN ADDRESS-SELECT name primary alternative` to promote an
alternative or `ADMIN ADDRESS-DROP name primary alternative` to forget one.
Both operands are 52-character base32 labels without a suffix. The daemon
checks membership and the current primary before updating the index.

In Destinations, press p to review signed changes or j to enter a name
and inspect its alternative destinations. Enter cycles through the
captured rows. Submit + to approve or promote, or - to reject or remove
the displayed alternative. Escape cancels. A clipped preview cannot
authorize an operation. Status J also shows memory pressure on a scale
of 1 to 3 while elevated.

## Local directory pages

`NETDB-PAGE routers all 0 0` starts a local scan. Press **f** to cycle
the current directory. Router filters include `ff`, `v4`, `v6`,
`reachable`, `family` (verified membership), `fast` (high bandwidth),
`legacy` and `modern` (below or at least the high-bandwidth version
floor, currently 0.9.62). These filters do not change peer selection.
The `leases` directory accepts `all`, `valid`, `expired`, `ls1`, `ls2`
(standard only), `encrypted` and `meta`.
The offset is a multiple of 200 below 8192.
Use the previous nonzero page.revision on subsequent requests. A stale
result clears the list and the TUI restarts from zero. The revision
covers filtered membership and timestamps in the bounded sample.
Counters can change independently. A plus after the total means that
the unfiltered sample reached its cap and omitted further records.

Switch lists with n, cycle filters with f and move with [ and ].
Router rows append an advisory reason and positive/negative tunnel
response counts. Unknown means no cached profile. Blocked and banned
take precedence over profile facts. This does not predict probabilistic
admission or perform a peer lookup. Legacy directory verbs keep their
row formats.

The operating panel prints four largest shares in tenths rounded up.
The order is verified family among signed members, published IPv4 /24,
published IPv6 /48 and exploratory hop identity. Zero means insufficient
observations (under 20), contention or an expired sampling budget.
Every 30 seconds the first status reader samples up to 1024 directory
entries and up to 1024 hop observations. This local sample can be biased.
The 25 ms cooperative cutoff cannot interrupt a lock acquisition.
Android displays only an advisory if a share exceeds half.
No group key leaves the sampler and no count changes routing or bans.
SSU2 IPC values are 0 for direct mode, 1 for a delegated bound port and
2 for requested delegation without an observed port.

## Router events

In Logs press e for the 32-entry process-local ring, / to match a
token or timestamp and x to hide the current view. Android Logs has
a separate events chip and local clear button. Neither clears files.
Each snapshot replaces the previous one. Rows are sequence, start
generation, observation time (Unix seconds), kind, previous and current
value separated by slashes. The first sequence minus one gives the
overwritten count. Use sequence for order even if the clock steps.
START and STOP mean lifecycle requests. ONLINE is transport intent.
IPv4 and IPv6 values follow RouterStatus in RouterContext.h. A process
exit discards all events and resets both counters.

## Reachability

Use p (IPv4) or P (IPv6) on Status or the corresponding Android Network
button to submit `ADMIN PEERTEST 4` or `ADMIN PEERTEST 6`. Success means
queued. A busy family, restricted route, offline state, disabled or
proxied SSU2 or the 120 second family cooldown can prevent scheduling.
The transport drops requests delayed over ten seconds and suppresses
staggered sends while offline.

Status J and Android Statistics report NTCP2 occupancy, capacity and
refusals in `metric.0`. Three additional fields give the current idle
timeout range in seconds (base and upper bound) and the number of idle
closes initiated. A shorter explicit session timeout still applies.

Status J and Android Statistics report `metric.6` as IPv4/IPv6 counts
of SSU2 peer test rounds that exhausted the selection budget without
an eligible candidate. Counters restart with the transport. Each round
counts once. Rejected commands and failed exchanges do not count.
The row contains no addresses or peer identifiers.

Status J and Android display UPnP configured / last observation and
seconds since observation. Codes are 0 unavailable, 1 idle, 2 probing,
3 no confirmed mapping and 4 mapping observed. This is the last operation
across ports and protocols. It cannot certify continued reachability.
Then for each family the reachability field includes RouterStatus,
RouterError, testing flag, seconds since last test start plus one
(zero means unknown), and local advertised SSU2 MTU or zero. The views
subtract one from nonzero ages. A test start does not imply a reply.

## Timed event diagnostics

In Logs press D, then enter three space-separated numbers. The component
is NTCP2 (0), SSU2 (1), netDb (2), tunnel creation (3), I2PSnark (4),
SAM (5), I2CP (6) or Streaming (7).
The threshold is warn (3), info (4) or debug (5). Choose 1 to 900 seconds
or 0 to clear. Android offers 300 seconds or a reset. LOG-WINDOWS returns
one window.N=level/remaining pair per component. ADMIN LOG-WINDOW uses
the same three numbers. A read shows the remaining time at that instant.
Only fixed events participate. Other diagnostics retain global filtering.
Global off suppresses all events. The logger clears overrides on restart.

## Address search and reviewed replacement

ADDRESS-FIND takes source (a all, f recorded subscription, u unknown),
a normalized prefix or *, a revision (0 initially) and the last scanned
name (* initially). At most 256 records are scanned for ten results.
Continue with the returned revision and next, even on an empty page.
Revision 0 in a reply invalidates the search. Source is a local sidecar
observation. It does not authenticate a signer. ADMIN ADDRESS-CAS takes
the reviewed nonzero revision, name and public destination. The book
checks the snapshot and existence under its mutation lock. Legacy
ADDRESS-REPLACE remains explicitly unconditional.

### Local aliases and private notes

On Destinations, press `j` and enter a name to review its primary and
alternate bindings. Press Enter to advance, `a` for aliases or `n` to
open a private note. Only an alternate can be promoted or removed.
Android exposes the same actions under Destinations and details.

- `ADDRESS-ALIASES source hash revision after` takes the same source
  and pagination fields as `ADDRESS-FIND`. Use a bare, canonical
  lowercase 52-character Base32 destination hash. Start with `0 *`.
  The local index includes primary and inactive bindings, returns up
  to ten names once each and never initiates a network lookup. Resume
  with the returned revision and last displayed matching name. A zero
  revision rejects the query or invalidates the cursor.
- `ADDRESS-NOTE name hash` reads that exact binding and returns
  `revision` and `note`. The latter is lowercase hex of single-line
  UTF-8 (at most 255 bytes before encoding), or `*` when absent.
  Encoding preserves spaces and provides no confidentiality. Missing
  bindings and unavailable storage are errors.
- `ADMIN ADDRESS-NOTE revision name hash note` requires the nonzero
  revision from that detail read. Save an empty note (`*`) to erase it.
  Concurrent changes invalidate the revision. Reopen the detail before
  editing again. Never include these requests or replies in diagnostics.
  General address listings do not include notes.

### Encrypted destination authorizations

Open NetDb, press t and then K. Use I to import, brackets to select,
and X to confirm revocation of the displayed entry. ACCESS-LIST returns
only alias, type, Unix expiry and a random revocation ticket. ADMIN
ACCESS-REVOKE takes that ticket. Keep these replies private.

After operator confirmation the client sends `ACCESS-PREPARE` on
the authenticated connection. The `ready=1` reply allows one
`ADMIN ACCESS-IMPORT` on that same connection within 15 seconds.
Neither command takes operands. At most 16 permits can be outstanding
and each connection can own only one. Reconnection cannot transfer
the permit. The queue checks its deadline before reading and consumes
it even when the file is absent or invalid. Never replay an ambiguous
result. Older clients must upgrade to use import.

Provision a private regular file named `lease-access` in the trusted
data directory, with one link. On POSIX use mode 0600 and the daemon
or root as owner. With delegated artifacts the storage worker must be
able to read the leaf. An unavailable worker never triggers direct I/O.
On Windows direct reads require a filesystem supporting persistent ACLs,
the daemon token user as owner and a protected DACL with explicit allow
entries for that user and optionally SYSTEM. Inherited permissions,
reparse points and other principals are refused.

Android uses the system document picker and a temporary read grant.
Select a regular, sized document. The app does not persist the grant
or pass its URI through JNI. One admission permits a single provider
open and one native import. A cancellation before native admission
prevents import, even if a provider ignores its cancellation signal.

Its first line contains six space-separated fields, in order, followed
by one LF and exactly 32 binary key bytes. The entire file must fit in
512 bytes. The fields are `v1`, a unique nonsecret alias (1–24 ASCII
letters, digits, underscore or hyphen), the local destination hash in
lowercase base32, the remote client-auth b33 label without suffix,
`dh` or `psk`, and the Unix expiration second. Do not put keys in
commands. The read permit does not authorize deleting the source.
Secure or remove the input after use. A later confirmed request can
read a file left in place.

Up to 16 grants live in memory. An explicit request or session key
takes precedence. Each new use checks today's store hash. Expiration
and revocation prevent new admissions. Active decryptions and cached
results may survive revocation. Shutdown clears the ring. Restart
does not read the file automatically.

## Long-term traffic charts

With `trafficarchive=true`, press `G` in Status or change the period in
Android Statistics to view six-hour and daily bandwidth. The two pages
contain 16 completed UTC intervals each, oldest first. A dash means no
sample. A zero is a measured idle interval. Android also lists every
download, upload and transit rate in reading order. These local pages
use `rates.4` and `rates.5` in TUI snapshots and stay outside I2PControl.

The feature defaults to off. It stores coarse traffic patterns that may
reveal when the router ran. No destination, tunnel, peer, individual
transfer, delay or log data is recorded. An interruption over five seconds,
a counter reset or a clock discontinuity can leave a gap. Restart discards
partial periods and ages completed periods before display. Expiration and
file removal require a running daemon with working storage.

Disable the option and restart to remove `traffic-history-v1` from the
data directory. Check for a purge error and verify the file is absent.
Removal does not erase backups or guarantee physical erasure. Older
versions ignore this new file. Purge before a downgrade.

## Event history filters

In the event view, search for `IPv4@1735689600` to select IPv4 changes
observed at or after that Unix second. Use `@1735689600` for all kinds
or `online@0` for every retained ONLINE transition. Android accepts
the same syntax. Ordinary text searches are unchanged. The TUI minus
count and Android history loss count indicate records overwritten
since the last local clear, before filtering. The daemon keeps 32
records in memory. A new start generation resets the local clear
cursor. The generation is process-local.

## Torrent session recovery and rate edits

Use L in the torrent view. Enter download and upload KiB/s and upload
slots, for example `256 64 4`, for temporary changes. Prefix with
`save ` to persist. Enter `start pause` for paused recovery or
`start 10` for a ten-minute delay. Zero minutes respects saved
intent immediately. Individual start and stop actions override holds.
Android offers the same choices in the limits dialog.

The local verbs are `TORRENT-STARTUP tunnel revision pause|minutes`
and `TORRENT-LIMITS-SAVE tunnel revision down up slots [peers]`.
Use `TORRENT-LIMITS-SET` with the same operands for temporary
adjustments. The optional peer ceiling is 1 to 40 per torrent.
Use the corresponding startup or limits revision from TORRENT-SESSION.
Check the subsequent snapshot
after the queued reply. Both views mark pending writes with […],
errors with [!], configured values with [cfg] and constrained limits
with [cap]. The daemon retains the previous limits after write failure.

## Proxy account administration

Provision in a new private directory using the HTTP mode of
`tools/scripts/provision-client-auth.pl` and install the resulting
`http.auth` privately in the router data directory. Treat both the
verifier file and individual token files as secrets. Use Digest
SHA-256 for the shared account policy. Basic requires a trusted local
connection. Replacing the list invalidates outstanding challenges.
Established streams keep their admission.

Press U on Status to confirm `ADMIN HTTP-ACCOUNTS-RELOAD`. The verb
accepts no data or file name. Invalid replacements leave the old policy
active. Metric 2 reports bootstrap phase, automatic floodfill, promotion
health and the HTTP account count. Health codes 0 through 4 mean no
sample, waiting for clock, skewed clock, waiting for transit and ready.
The Android statistics screen reads the same row.

### Runtime policy refresh

On Status, K sends `ADMIN SAM-ACCOUNTS-RELOAD`, L sends
`ADMIN BLOCKLIST-RELOAD` and U reloads HTTP accounts. All three require
confirmation. Android Runtime Administration sends the corresponding closed
operation with a fixed zero placeholder and revision zero. No path, token,
account name or credential can accompany these requests. A SAM acceptance
only queues the replacement on the bridge. Check the revision after refresh.
The bootstrap row ends with HTTP account count, SAM account count, SAM
revision and the total of merged IPv4 ranges, IPv6 addresses and router
hashes. These counters do not grant authorization.

### Transport and build observations

On status responses, `metric.7` contains NTCP2 IPv4, NTCP2 IPv6, SSU2 IPv4
and SSU2 IPv6 masks. Values 1, 2, 4 and 8 denote versions 2, 3, 4 and 5
seen at establishment over the last 900 seconds. The masks reset on
restart. A zero mask is inconclusive. The separate `hybrid` marks report
current local configuration, provider and publication conditions.

`metric.8` counts attempted NTCP2, SSU2 and mesh sessions, reused
attempts, capacity fallbacks and capacity refusals. `metric.9` and
`metric.10` describe client and exploratory builds. Each reports mean
milliseconds, sample count, slot limit and reason (0 normal, 1 slow,
2 recovering, 3 local queue lag).

### Offline tunnel signatures

A delegated tunnel may append an eighth service field, one of
`valid`, `soon` (30 days), `urgent` (11 minutes) or `expired`.
Legacy seven-field records carry no warning. In the service view
press `o` for `TUNNEL-OFFLINE <ticket>`. The response describes
the current signer, before any asynchronous reread. Only a running
service with a registered simple private leaf can request one.
The reader coalesces requests with a 15-second floor and checks
periodically every five minutes. Restart for other key paths.

### Queue and path evidence

The status detail view scrolls over the actual row count. The two
latency rows report dispatch and RouterInfo persistence respectively.
Each side (waiting and execution) has a sample count and upper bounds
for p50 and p95 in milliseconds. Zero samples means unknown. A bound of
60001 means over one minute. Current and five prior monotonic minutes
are retained. These are local operations, not round trips.

The SSU2 close row counts retained closures, replies, confirmations,
refusals and expirations. These totals exclude peer identifiers.
The optional connectivity row explains IPv4 and IPv6 independently.
Missing evidence cannot establish a firewall or an accessible route.

### Private bindings

Search with `p *` in the address search prompt. To add or remove a
binding on that page enter `+ name destination` or `- name`. The usual
affirmative confirms a strict change. Only `!` allows shadowing or
revealing a public name. Android uses a separate checkbox.
The commands PRIVATE-BIND and PRIVATE-REMOVE require a current private
revision. The private file is used by configured tunnel clients only.
Public queries and exports exclude these records. Restart an existing
tunnel to pick up a changed binding.

## Review the previous network plan

In Status press w and replace the first field with R to review the last
saved values. Android offers Review previous settings in the editor.
Confirm the comparison before saving. The change applies on the next
startup. NETWORK-POLICY reports policy.previous when available. Write
the seven selected values with the current pending revision. A stale
write fails even if the previous values still match.

The local network-plan-v1 leaf accepts the original single plan. On
save it stores pending and previous records separated by one ASCII
vertical bar, in one atomic replacement within the existing 128-byte
limit. Revisions must be consecutive. The first save retains the
original defaults at revision zero. Before downgrading, stop the router
and retain only the first record without the separator or a newline.
Explicit configuration still locks the group. Active means loaded at
startup, not that reachability has been confirmed.

## Passive setup guidance

An optional `policy.observed=down/up` pair in NETWORK-POLICY reports
the second-highest completed one-minute rate per direction across the
latest eight consecutive intervals, in whole KiB/s. A producer older
than five seconds, a gap or an out-of-range value suppresses both.
These rates describe demand under current limits. They cannot establish
line capacity. The guide still needs operator input and confirmation.

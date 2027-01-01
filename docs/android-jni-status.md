<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: Android Binder and JNI contracts.
-->

# Android JNI status and log snapshots

`RouterService` owns the native router in `:router`. The presentation
process requests operations and receives immutable data through Binder.
See [Android architecture](android-modernization.md#process-ownership)
for process roles and service lifetime.

## Optional chat sessions

The [IRC adapter](architecture/irc.md#android-session) uses a separate
`IIrcSession` interface and the `IrcNative` JNI class. It does not expose
router control operations. Its library has its own entry point declarations
in `dev_uhden_i2pd_router_IrcNative.h`. The Android workflow compares
these with the compiler header and the exports of `libopeni2pd_irc.so`
for both ABI splits. The installed-service test uses synthetic frames
and opens no tunnel.

## Follow a request

Paths in this table start at `android/app/src/main/`. Java classes
live under `java/dev/uhden/i2pd/router/`.

| Boundary | Authoritative sources | Responsibility |
|---|---|---|
| Fragment to service client | `RouterViewModel`, `RouterRepository`, `RouterControlClient` | Own view-independent state and submit operations on a bounded queue |
| Binder | `IRouterControl.aidl`, `IRouterObserver.aidl`, `RouterControlOp`, `RouterControlEndpoint`, `RouterControlCodec` | Authenticate the owner, check the operation envelope and page bounded results |
| Router worker | `RouterService`, `DaemonWrapper`, `ServiceOwnerEpoch` | Serialize router work, reconcile starts and stops and publish results for the current owner |
| JNI | `I2PD_JNI.java`, `cpp/dev_uhden_i2pd_router_I2PD_JNI.h`, `cpp/i2pd_android.cpp` | Keep method names, signatures, calling convention and process roles aligned |
| Native lifecycle | `cpp/DaemonAndroid.cpp`, `cpp/DaemonLifecycle.h` | Guard access to the embedded daemon during startup, operation and teardown |
| Snapshot decoding | `RouterStatusParser`, `RouterSnapshot`, `LogEntry` | Bound input and preserve missing data before sending it to the UI |

### Private router control

Version 1 of `IRouterControl` admits the application UID and binds a
positive session generation to the calling PID. Observer death retires
the session. A later binding acquires a new generation.

| Resource | Bound |
|---|---|
| Active sessions | 4 |
| Pending requests per session | 16 with increasing request IDs |
| Argument envelope | Up to 33 strings, 8,192 UTF-16 units each and 30,720 units in total. Individual operations impose stricter limits. |
| Result size | 1 MiB |
| Retained results per session | 20 deliveries and 3 MiB in total |
| Result pages | 16 KiB, aligned nonnegative offsets, 30-second delivery expiry |

`RouterControlOp.decode` checks the operation number, flags, argument
count and allowed values before dispatch. The service and native code
validate the operation again. The oneway observer announces a result.
The client reads its pages and releases the delivery. Large log batches
keep complete recent rows within the byte budget. The codec uses a fixed
record layout and bounded counts, with no arbitrary Java object loading.

The normal request deadline is 30 seconds. Document and storage operations
listed in `RouterControlOp.deadlineMillis` have 120 seconds. Creation has
31 minutes. These request deadlines are separate from delivery expiry
and from the [storage broker's deadlines](torrent/saf-storage.md).
A timeout can prevent queued work from starting. Once admitted, a change
can persist even if its reply disappears. Reconnect, inspect current
state and obtain a fresh decision before repeating a mutation.

## getStatusSnapshot()

`RouterService.pollBlocking` reads the service flags and the native
status string on the worker when the daemon state allows it. One poll
can be in flight. The listener-driven loop schedules its next poll
one second after completion. Sampling different subsystems takes time,
so fields can reflect slightly different instants.

`BuildStatusSnapshot` in `i2pd_android.cpp` writes newline-separated
`key=value` fields without a trailing newline. Decode by key. The
following excerpt illustrates the syntax with synthetic data.

```text
status=OK
statusCode=0
error=None
uptime=123
online=1
inRate=180
outRate=90
inRate15=160
outRate15=80
ipv4=NTCP2|192.0.2.1|1234|1;SSU2|192.0.2.1|1234|0
ipv6=NTCP2|[2001:db8::1]|1234|1
```

### Fields

| Group | Keys and interpretation |
|---|---|
| Router state | `status`, `statusCode`, `error`, `errorCode`, `uptime` in seconds and the transport `online` flag |
| Network | `ntcp2` and `ssu2` indicate bound transports. `peers` counts transport peers and `routers` counts router records in memory. `reseeding` reports discovery activity. |
| Tunnels | `inbound`, `outbound` and `transit` are separate counts |
| Traffic | `inRate`, `outRate`, `inRate15` and `outRate15` are bytes per second. The last two use the transport's 15-second rate. `totalIn`, `totalOut` and `totalTransit` are byte counters. |
| Closed periods | `rateGeneration`, `rates1` through `rates3` and optional archive `rates4` and `rates5` |
| Addresses | `ipv4` and `ipv6` describe endpoints from a copy of the local RouterInfo |
| Operational diagnostics | `daemon/OperationalMetrics.h` publishes queue, transport, selection, reachability, diversity, progress, clock, memory and event fields. The Java parser selects bounded rows for presentation. |

`StatusName` maps native states to `OK`, `Firewalled`, `Unknown`,
`Proxy`, `Mesh` or `Stan`. `ErrorName` maps errors to `None`,
`ClockSkew`, `Offline`, `SymmetricNAT`, `FullConeNAT`,
`NoDescriptors` or `Unknown`. Keep these tokens stable and translate
their display forms in Android resources.

`RouterStatusParser` rejects a batch longer than 131,072 UTF-16 code
units. It splits a field at the first equals sign, trims both parts,
limits keys to 64 units and uses the last occurrence of a repeated
key. Unused keys have no presentation effect. Service flags, Java state,
start result and graceful-stop time arrive separately from the service.

### Missing and partial data

A normal status code can be zero. The fixed native Starting, Stopping,
Stopped and Error responses carry `statusCode=-1`. Their zero-valued
placeholders supply no observations. The service uses
`RouterSnapshot.empty` when status is absent. A missing native symbol
disables further calls to that optional entry for the service instance.
A disconnected repository clears its last snapshot.

`RouterSnapshot.hasStatus()` requires a started daemon, a nonnegative
code and a nonempty status other than `Unknown`. The development parser
maps missing, malformed and out-of-range codes to `-1`. An observed code
uses canonical unsigned decimal digits and fits in a signed Java `int`.

The parser keeps valid zero measurements. Missing or malformed uptime,
byte totals and rates use `-1` in the existing signed long fields,
including the Binder round trip. Valid decimal measurements use ASCII
digits, omit signs and extra leading zeros and fit in a signed long.
Render missing measurements as unavailable. Never pass the marker to
a formatter that clamps negative inputs to zero.

### Closed traffic periods

`libi2pd/TrafficHistory.h` keeps 16 slots per period, oldest first.
A dash marks an incomplete observation. The `rates1`, `rates2` and
`rates3` intervals are 60, 300 and 3,600 seconds. When the archive
is available, `rates4` and `rates5` add 21,600 and 86,400 seconds.
Each field contains three pipe-separated series for received, sent
and transit rates. Each series has 16 comma-separated values.

The first three periods can append three delay series when the complete
field fits 1,024 characters. They give tunnel test round-trip time and
the oldest netDb and tunnel queue ages in milliseconds. An unavailable
column, malformed series or unavailable sample yields a negative marker.
Keep optional archive columns and
[rolling live observations](android-modernization.md#traffic-and-accessibility)
separate. The native `rateGeneration` field and the activity's session
generation have different owners.

### Diagnostics and address lists

The current fixed metrics layout uses 24 base rows and five clock rows.
Clock fields report synchronization, applied and target offsets in
milliseconds, consensus and consensus age in seconds. Missing or invalid
synchronization and offset fields yield an unknown clock. The UI treats
all clock rows as diagnostic data. The on-demand `NETDB-COUNTS` review
reports aggregate ages and types with partial-result indicators. It
runs only on an explicit request.

Each address is `transport|host|port|published`. A semicolon separates
records. The native copy omits unspecified hosts and unsupported transport
styles. IPv6 literals have brackets. Java strips the brackets, bounds
transport and host strings, skips missing names and nonpositive ports,
and retains at most 32 addresses across both families. A published flag
describes the local RouterInfo. It cannot establish external reachability.

## getRecentLogs(long afterSequence, int limit)

The native logger retains 512 recent records. JNI returns records newer
than the nonnegative cursor and clamps the requested count to 1–256.
An empty string means no rows were returned. Each line has this shape.

```text
sequence|timestampSeconds|numericLevel|text
```

Split only at the first three vertical bars because text can contain
more. The timestamp is Unix time in seconds. Numeric levels run from 0
through 5 for none, critical, error, warning, information and debug.
`Log::Append` limits the ring copy to 512 bytes and flattens control
characters below 0x20 except tab. A sequence gap can indicate eviction.

The service requests up to 200 rows per poll and retains up to 1,000
entries before the Binder byte limit. The Java parser rejects oversized
batches, limits message text to 16,384 UTF-16 units and skips stale
sequence numbers. The service uses a log epoch to prevent an old poll
from undoing **Clear logs**. Clearing the presentation leaves files
on disk unchanged.

Render messages as plain text. Bounded text can still contain names,
addresses, file details or diagnostics. Keep raw logs, credentials,
identities, private keys, provider URIs and full requests out of reports.

## Native lifetime and authority

A process claims one native role before privileged entry. Router-only
operations check `AdmitProcessRole`. `StorageBroker` owns provider work.
The isolated `Su3Verifier` installs its restrictions before processing
signed archives. A conflicting role cannot start another router.
See [process capabilities](security/process-capabilities.md#android).

- `DaemonLifecycle` publishes the transition from Stopped through
  Starting to Running. `NativeCallGuard` protects access to running
  state. The status path can return a fixed transitional response
  without waiting behind a long start or stop. A canceled start
  reports `start-canceled`. Cleanup must finish before a successor
  reuses daemon state.
- Convert ordinary UTF-8 output to UTF-16 at the JNI string boundary.
  Check lengths before conversion and handle allocation failures.
  Binary torrent metadata and UTF-8 command bytes use bounded byte
  arrays. `buildTorrentMetadataTiered` permits the Router and
  StorageBroker roles. The Java `buildTorrentMetadata` wrapper assigns
  one tracker per tier.
- `requestReseed` starts the configured job. `getReseedStatus`
  reports its progress. Runtime log level changes accept a closed set
  of tokens. Starting and stopping a named tunnel changes its running
  state. Persistent configuration uses a separate review path.
- The address book UI reviews replacements against a specific search
  revision using `ADMIN ADDRESS-CAS`. Reject stale revisions and refresh
  the displayed entry. A generic add result or an old confirmation
  cannot establish that the user reviewed the current mapping.
- A `TREE` request carries the tunnel index and five strings. These
  identify the tunnel name, infohash, URI, transfer ID and original
  positive list revision. The service reserves the command position
  and a mapping ticket, confirms the current detail and calls
  `prepareSafMappingChange` with the ticket, tunnel, ID and revision
  before persisting a grant. A provider failure can leave a requirement
  to verify the current pieces. The ticket ends in `finally`. See
  [torrent storage](torrent/saf-storage.md) for admission and recovery.

## Verification

Trace Java declarations, the checked-in header, C++ definitions,
compiler-generated headers and exported libraries for each selected
ABI. The [Java and DEX stages](android-java25.md#verification-stages)
exercise different parts of that chain. Review `RouterStatusParserTest`,
`LiveTrafficHistoryTest` and `test-android-daemon-lifecycle` together
with Binder ownership, cancellation and process-death cases. Host
fixtures leave actual Android lifecycle and provider behavior open.

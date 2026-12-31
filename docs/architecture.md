<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# How the router works

A router maintains connections to other routers. A local application uses a
**destination** to communicate through those routers. One router can host many
destinations, each with its own identity and delivery state. Keep this boundary
in mind when tracing a connection failure. A working transport session says
little about whether a particular destination can be reached.

## Components and ownership

The build separates protocol state, local services, optional clients and
process-isolated workers. A component owns the state it exposes; passing a
reference or callback across a boundary does not transfer lifetime.

| Component | Purpose and responsibilities | Dependencies | Ownership and concurrency |
|---|---|---|---|
| `libi2pd` core | Protocol and cryptography: identities, signatures, RouterInfo, LeaseSets, I2NP, garlic, tunnels, streaming, datagrams, netDb, transports, router context and persistent storage helpers | OpenSSL/LibreSSL, zlib, Boost headers/`program_options`, Threads | Singleton services (`netdb`, `tunnels`, `transports`, `context`) own their worker threads and Asio executors; snapshots protect administrative reads |
| `libi2pdclient` client layer | Local destinations, client services, SAM, BOB, I2CP, HTTP/SOCKS proxies, I2PTunnel, address book, reseed client and native torrent engine | `libi2pd`, Boost.JSON/URL when torrents are enabled | `ClientContext` owns destinations and optional services; each local service runs on an executor and validates its own peer input |
| `daemon` | Process lifecycle, configuration, platform service integration, UPnP/NTP, I2PControl, sybil service and the shared administrative dispatcher | `libi2pd`, `libi2pdclient`, `libi2pdlang`, `i2pd_privsep` | `Daemon_Singleton` owns startup, rollback and shutdown ordering; one administrative queue serializes destructive operations |
| `i2pd_privsep` | Framed local IPC, supervisor/worker lifecycle and platform sandbox adapters (Linux, OpenBSD, FreeBSD/Capsicum, Windows) | Threads and platform libraries/capability probes | Each worker owns a delegated root or role; generation and request IDs reject stale or replayed replies. The core still retains network and write authority |
| `tui` | Terminal presentation, keymaps, preferences and local client requests | ncursesw on Unix or Win32 console; Boost headers; no router archives | One console thread per client process; display state is derived from immutable snapshots. Never owns router state |
| `mail` / `irc` | Optional desktop clients and optional OpenPGP/OTR providers | `i2pd_application_support`, `libi2pdlang`, OpenSSL, console backend; optional GPGME or libotr/libgcrypt | Each client process owns its session state; providers stay outside the router/TUI/JNI binaries |
| `applications` | Shared local socket, route guard, private storage, console runtime, credential and capability adapters | OpenSSL Crypto and platform APIs | Adapters own bounded per-operation state and fail closed when a required mechanism is unavailable |
| Android app and JNI | Material 3 Views UI, Binder control, foreground router service, SAF storage broker, isolated SU3 verifier and IRC session | Android SDK/NDK, JNI libraries, shared C++ core | Processes are separated by role; shared UID limits isolation. JNI checks lifecycle state and bounded arrays before crossing the boundary |
| tools | Native auxiliary utilities and `i2pdctl` | In-tree libraries; Perl for `i2pdctl` | Short-lived or operator-invoked processes; no implicit router authority |

## Startup and shutdown

Start with `daemon/i2pd.cpp` and `daemon/Daemon.cpp`. The daemon coordinates
process-wide services. Configuration and data paths determine which keys,
storage handlers and listeners the process will use. The diagram shows
startup dependencies within the daemon. A box represents a subsystem and
can span several threads.

```mermaid
flowchart TD
    I[Init: config, crypto, storage, router identity] --> L[Logging service]
    L --> N[Network database]
    N --> X[UPnP and time sync when enabled]
    X --> T[Transports]
    T --> P[Tunnels]
    P --> R[Router context services]
    R --> C[Client context services]
    C --> A[I2PControl when enabled]
    A --> S[Sybil service, admin queue, TUI endpoint and monitors]
```

The arrows show the principal order of service startup in
`Daemon_Singleton::start`. Initialization (`init`) runs earlier and rolls
back completed phases in reverse if a later phase fails: the phase ledger
covers logging, crypto, router-storage authority, data-storage authority and
router context. The daemon initializes cryptography and installs the selected
storage handlers before initializing the router context, when it needs access
to persisted router identity. A failure at this point belongs to
initialization, even if a transport appears later in the log.

Starting a subsystem allows work to begin. It does not imply that peer
discovery has completed or that tunnels already exist. Check the first
startup error before investigating dependent services. Transport startup
failure triggers cleanup. Failure to start configured I2PControl also fails
startup. Failure to open the optional TUI endpoint leaves a headless router
running.

Shutdown stops the progress/traffic monitors, TUI IPC, administrative queue,
sybil service and I2PControl before the client context, UPnP/NTP, router
context, tunnels, transports and network database. Persistence is drained
before delegated storage workers are revoked and stopped; logging remains
available until the components that can still report errors are quiescent.
Review startup rollback separately from normal shutdown when adding a
service.

## Follow an outbound stream

1. A local SAM client or a proxy submits a request to a service in
   `libi2pd_client/`. `ClientContext.cpp` manages services and local
   destinations. `AddressBook.cpp` resolves familiar names to destination
   information. A name match alone does not provide a delivery route.
2. In `libi2pd/`, `Destination.cpp` manages destination lookups and tunnel
   use. The remote LeaseSet supplies the delivery information, including
   expiring inbound tunnel leases. A lookup can time out even if other
   destinations work.
3. `Streaming.cpp` tracks ordered delivery and retransmission for a stream.
   `Datagram.cpp` handles separate messages for datagram clients.
   `Garlic.cpp` handles encrypted bundles of messages and delivery
   instructions. Keep session state with the intended recipient.
4. `TunnelPool.cpp` manages tunnel selection and renewal. Outbound traffic
   travels through an outbound tunnel toward a remote inbound gateway.
   `TunnelGateway.cpp` and `TunnelEndpoint.cpp` handle packing and
   reassembly. `TransitTunnel.cpp` handles participation in other routers'
   tunnels.
5. `Transports.cpp` manages peer connections and queues messages for a
   next hop. `NTCP2.cpp` runs over TCP. `SSU2.cpp` and `SSU2Session.cpp`
   handle UDP traffic and session state. Transport acknowledgment alone
   cannot confirm delivery to a remote application.

For inbound traffic, follow the decoded I2NP message through
`I2NPProtocol.cpp`. Routing depends on message type and delivery instructions.
Database messages can go to the network database, tunnel traffic to tunnel
processing, and locally addressed garlic messages to decryption and dispatch.
A participating router need not host either application's destination.

## Discovery, trust and persistence

`NetDb.cpp` manages router information, lookup requests and database messages.
RouterInfo describes a router and its published transport addresses. LeaseSets
describe how to reach destinations. Floodfill routers participate in publishing
and answering lookups. Inspect `RouterInfo.cpp` and `LeaseSet.cpp` for record
parsing and validation. When debugging a rejected update, compare the identity,
signature, publication time and expiration relevant to that record type.
A record recovered from disk can be stale.

`Crypto.cpp`, `CryptoKey.cpp` and `Signature.cpp` connect protocol code to
cryptographic operations. CMake probes the selected OpenSSL or LibreSSL
headers and libraries. Check both the probe and the caller before assuming
an algorithm is available. Preserve the exact signed bytes across parsing
and serialization. Keep private keys out of logs, status snapshots and
test reports.

## Concurrency and process boundaries

The database and transport managers each run a thread. Database messages can
cross a queue through `NetDb::PostI2NPMsg`. Destination callbacks use Asio
executors and timers. An object held alive by a callback may belong to a
stopped service. Check the current run and cancellation state before
applying results. During teardown, stop accepting work, cancel pending
operations and join the owning thread before releasing its resources.

The daemon can delegate specific operations to separate processes. For
example, the Unix logging supervisor manages a writer process. Storage
workers accept restricted requests for designated files or artifacts.
A failed delegated write must not trigger a retry through unrestricted
filesystem access. The core retains significant network, key and persistence
authority. The actual boundary depends on platform and configuration.

- [Architecture decisions](architecture/README.md) explain the tradeoffs.
- [Process capabilities](security/process-capabilities.md) map privileges to roles.
- [Worker protocol](security/ipc-protocol.md) describes request validation.
- [Privilege separation](security/privilege-separation.md) describes platform limits.

## Invariants and error handling

- **Ownership before sharing.** Services publish snapshots or shared
  ownership handles; callbacks that may outlive a stop capture a weak or
  generation-checked target. A stopped executor does not prove that pending
  work has drained.
- **Signed bytes are canonical.** Parser and serializer paths preserve the
  exact signed representation. Validation failures refuse the record rather
  than repairing it in memory.
- **No silent authority escalation.** A failed delegated write, sandbox
  install, provider probe or mandatory service start fails closed. It never
  falls back to unrestricted filesystem access or a different provider.
- **Bounded admission.** Network, IPC, SAM/I2CP, torrent and Android
  boundaries reject oversized frames, counts and paths before allocation or
  dispatch. Per-operation limits may be smaller than the framing ceiling.
- **Fail startup before dependent services.** Transport startup failure tears
  down UPnP/NTP and the database; a configured I2PControl failure stops the
  services that already started. Optional TUI socket failure leaves the
  router running headless.
- **Ambiguous writes are not retried automatically.** Once an administrative
  mutation may have been admitted, a lost acknowledgment requires
  reconnecting, observing current state and obtaining a fresh decision.
- **Secrets stay out of diagnostics.** Private keys, credentials, tokens and
  full user requests are not logged, placed in snapshots or copied into test
  reports. Status and log paths bound and sanitize data before presentation.

## Administration and applications

| Entry point | Where to follow a request | Ownership and failure boundary |
|---|---|---|
| Command line | `daemon/i2pd.cpp`, `libi2pd/Config.cpp` | Startup options select process settings. Check the effective configuration before investigating a listener. |
| Terminal | `tui/`, `daemon/TuiServerCommon.cpp` | The terminal reads snapshots. The daemon serializes destructive and router-wide operations on its administrative queue. Check the operation result before refreshing the view. |
| Android | `android/app/`, `daemon/Daemon.cpp` | The app bridge uses the shared dispatcher without starting a desktop TUI socket. Java and native resource lifetimes meet at the [JNI boundary](android-jni-status.md). |
| Native BitTorrent | `libi2pd_client/Torrents.cpp`, `TorrentsState.cpp`, `TorrentStorageWorker.cpp` | The client owns transfer state. Storage requests and resume data have separate failure modes. Check piece integrity before treating recovered data as complete. |

See the [terminal protocol](tui-ipc.md), [torrent engine](torrent/architecture.md)
and [Android storage broker](torrent/saf-storage.md) for request formats and
platform-specific behavior. For external clients, start with the
[API guide](developer-guide/README.md).

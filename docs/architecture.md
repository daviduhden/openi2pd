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

## Startup and shutdown

Start with `daemon/i2pd.cpp` and `daemon/Daemon.cpp`. The daemon coordinates
process-wide services. Configuration and data paths determine which keys,
storage handlers and listeners the process will use. The diagram shows
startup dependencies within the daemon. A box represents a subsystem and
can span several threads.

```mermaid
flowchart TD
    D[Daemon initialization] --> N[Network database]
    N --> T[Transports]
    T --> P[Tunnels]
    P --> R[Router context]
    R --> C[Client context]
    C --> A[Administration]
```

The arrows show the order of service startup in `Daemon_Singleton::start`.
Initialization runs earlier. The daemon initializes cryptography
and installs the selected storage handlers before initializing the router
context. This is when it needs access to persisted router identity. A failure
at this point belongs to initialization, even if a transport appears later
in the log.

Starting a subsystem allows work to begin. It does not imply that peer
discovery has completed or that tunnels already exist. Check the first
startup error before investigating dependent services. Transport startup
failure triggers cleanup. Failure to start configured I2PControl also fails
startup. Failure to open the optional TUI endpoint leaves a headless router
running.

Shutdown stops administrative entry points before the client context, router
context, tunnels, transports and network database. Storage and logging must
remain available to the components that still need to save state or report
errors. Review startup rollback separately from normal shutdown when adding
a service.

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

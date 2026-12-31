<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# I2P and openi2pd glossary

## Core concepts

- **I2P** is an overlay network that carries messages between endpoints
  through encrypted tunnels. It is not a complete anonymity system; the host
  OS, same-UID processes, applications, accounts and content can still
  disclose identity.
- A **router** connects to I2P peers, builds tunnels, maintains the network
  database and routes traffic for configured applications. Starting the
  router does not redirect unrelated applications or system routes.
- A **Destination** is a cryptographic application endpoint. Its private keys
  preserve its identity and address across tunnel changes. Changing keys or
  reusing a destination across activities can change or link the associated
  activity.
- A **client tunnel** maps a local TCP listener to a remote I2P destination
  and port. A **server tunnel** maps a local service to an I2P destination for
  inbound clients. In openi2pd, both are configured as named sections in
  `tunnels.conf`.
- An **eepsite** is a website hosted inside I2P, commonly through an HTTP
  server tunnel that forwards to a local web server. Users reach it through an
  I2P HTTP proxy or another I2P-aware client.
- **Multihoming** hosts the same destination on multiple routers by sharing
  its private key. It can add redundancy but increases key exposure and
  coordination requirements.
- A **family** is a group of routers operated by the same entity, identified
  by a family name and certificate. It does not prove that its members are
  trustworthy.

## Names, destinations and discovery

- A **Destination** can be written in **Base64 (B64)**, which encodes the full
  binary destination. A **Base32 (B32)** address such as
  `example.b32.i2p` encodes the hash of the destination. **b33** addresses
  encode blinded destinations with an optional secret.
- The **address book** maps human-readable `.i2p` names to destinations.
  Entries can be added manually, imported from hosts files or loaded from
  subscriptions. Different routers can resolve the same name differently;
  verify a destination with its owner.
- **I2PSnark** is the Java BitTorrent client for I2P. The
  [native BitTorrent engine](user-guide/torrents.md) implements related
  functionality and exchanges traffic only inside I2P; Java compatibility
  requires separate validation.
- **Reseeding** bootstraps a new router by obtaining signed RouterInfo
  bundles from configured HTTPS servers, local SU3 files or other configured
  sources. SU3 signature verification is mandatory.
- **RouterInfo** is a signed router record containing its identity, addresses
  and capabilities. **Router identity** refers to the router's key material
  and identity; keep its private keys private.
- A **Lease** authorizes a specific inbound tunnel to receive messages for a
  destination. A **LeaseSet** is the set of leases advertising how to reach a
  destination through its inbound tunnels. LeaseSet2 and encrypted LeaseSet
  variants add flexibility and access control.

## Network internals

- The **network database (netDb)** is the distributed store of RouterInfo and
  LeaseSet records. Each router keeps a partial local copy on disk and in
  memory.
- A **floodfill** router stores and answers netDb lookups. Manual participation
  is controlled by `floodfill`; automatic participation is opt-in through
  `floodfillauto` and requires bandwidth, uptime, reachability and peer
  conditions. Hidden routers cannot join automatically.
- A **tunnel** is a one-way encrypted path through a sequence of routers. An
  application tunnel in openi2pd is a configured local mapping that uses these
  paths.
- The **tunnel gateway** is the first router in a tunnel. For inbound tunnels
  it is listed in the LeaseSet; for outbound tunnels it is the originating
  router. The **tunnel endpoint** is the last router: the outbound endpoint
  meets the destination's inbound gateway, and the inbound endpoint connects
  to the destination service.
- **Transit tunnels** are tunnels your router carries on behalf of other
  users. `notransit`, `bandwidth` and `share` control participation;
  firewalled routers have limited participation.
- **Exploratory tunnels** are a separate pool used for netDb operations,
  router discovery and testing client tunnels.
- **NTCP2** is the encrypted TCP transport for I2NP messages between routers.
  **SSU2** is the current encrypted UDP transport with semi-reliable delivery.
  Both support post-quantum modes when the selected cryptographic provider
  supports them.
- **I2NP** (I2P Network Protocol) defines router-to-router messages above the
  transports for netDb operations, tunnel building and end-to-end delivery.
- **Garlic routing** bundles multiple messages ("cloves"), each with delivery
  instructions, inside an encrypted envelope.
- A **DHT (distributed hash table)** stores key-value records across peers.
  The native torrent client can use an I2P-only DHT when enabled; it does not
  use clearnet BitTorrent DHT nodes.
- **Router caps** are short capability flags published in RouterInfo.
- **Network status** describes reachability and integration: **OK** means
  fully integrated; **Firewalled** means the router cannot receive direct
  inbound connections but still works as a client using outbound paths and
  introducers; **Testing** is a temporary startup or reachability-probe
  state. A start command alone does not establish network readiness.

## Application interfaces

- **SAM** (Simple Anonymous Messaging) is a local socket API that applications
  use to create sessions and send streams or datagrams. Desktop default:
  `127.0.0.1:7656` TCP with UDP below it. It supports optional authentication
  and TLS; keep it on loopback unless a protected access plan exists.
- **BOB** (Basic Open Bridge) is a legacy local application protocol. It is
  disabled by default, loopback-only and intended only for compatible legacy
  clients.
- **I2CP** (I2P Client Protocol) is the client-router protocol over TCP or a
  local socket, default port 7654. It is disabled by default and supports
  optional authentication and TLS.
- **I2PControl** is an optional local administrative API (HTTPS or a Unix
  socket), disabled by default and used by `i2pdctl`. Protect its credential
  artifact `i2pcontrol.passwd` as a secret.
- **Streaming** provides ordered, reliable connections over I2P. A
  **datagram** carries an individual message without a reliable stream.
- An **outproxy** is an I2P service that forwards traffic to the ordinary
  Internet. The exit operator adds another party to the route and can observe
  requests leaving I2P.

## Running and administering openi2pd

- The **TUI** is `i2pd-tui`, a terminal client that connects to a running
  router over a local IPC socket or named pipe. It is interactive and is not a
  service; closing it leaves the router running.
- **IPC** means interprocess communication. A **worker** handles a limited task
  in a separate process. A **daemon supervisor** is software that starts,
  monitors and restarts worker processes. It is distinct from a human release
  or validation reviewer, who reviews changes and release evidence.
- **Privilege separation** restricts the resources each process may access.
  Separate threads alone share process privileges. openi2pd's isolated
  workers are opt-in and platform-dependent; the router core still retains
  network access, persistent writes and long-term keys.
- **Command line modes**: in the 4.3.0 development tree, `i2pd-tui --query`,
  `--apply`, `--json` and `--watch-progress` use the same local channel for
  single requests or progress monitoring. Check `i2pd-tui --help` for the
  installed binary.
- **Data directory**: private storage for router keys, netDb, destination
  keys, configuration and torrent state. Personal Unix default is `~/.i2pd`;
  packaged Linux services use `/var/lib/i2pd`; OpenBSD services use
  `/var/i2pd`; Windows uses `%APPDATA%\i2pd`. `--datadir` overrides the
  default. Keep ownership and permissions private and stop the router before
  copying files.
- **JNI** (Java Native Interface) connects the Android Java application and
  the native router libraries. Android's **Storage Access Framework (SAF)**
  lets a user grant access to specific documents or directory trees rather
  than broad filesystem storage. The app's private state lives under its
  app-specific `open-i2pd` directory.

See the [architecture guide](architecture.md),
[protocol specifications](protocols/README.md),
[security documentation](security/README.md) and the
[I2P network documentation](https://i2p.net/en/docs/) for further detail.

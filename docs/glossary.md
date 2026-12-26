<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# I2P and openi2pd glossary

## Connecting applications

- **I2P** is an overlay network that carries messages between endpoints using encrypted tunnels.
- A **router** connects to peers and handles traffic on behalf of applications.
- A **Destination** is a cryptographic application endpoint. Keep its private keys to preserve its identity.
- An **address book** maps human-readable names to destinations. Two routers can have different mappings.
- **SAM** is a local socket API that applications use to create sessions and send data.
- **I2CP** is the binary protocol between an I2P client and its router.
- **Streaming** provides ordered connections. A **datagram** carries an individual message without a reliable stream.
- **I2PSnark** is the Java BitTorrent client for I2P. The [native torrent engine](user-guide/torrents.md) implements related functionality.

## Inside the network

- **Reseeding** supplies initial peer records so a router can find other routers.
- **RouterInfo** is a signed router record describing identity, addresses and capabilities.
- A **tunnel** is a one-way path through routers. An application tunnel also describes a local service mapping that uses these paths.
- A **LeaseSet** advertises how to reach a destination through its inbound tunnels.
- The **netDb** is the distributed database of router and destination records. A **floodfill** router participates in storing and answering lookups for these records.
- **NTCP2** and **SSU2** carry encrypted peer traffic over TCP and UDP respectively.
- **I2NP** defines messages that routers exchange. **Garlic routing** bundles messages with individual delivery instructions in an encrypted envelope.

## Running the software

- The **TUI** is the terminal user interface for a running router.
- **IPC** means interprocess communication. A **worker** handles a limited task in a separate process. A **daemon supervisor** manages worker lifetimes. It is software, distinct from a human release reviewer.
- **Privilege separation** restricts the resources each process may access. Separate threads alone share process privileges.
- **JNI** connects Java and native code. Android's **Storage Access Framework (SAF)** lets a user grant access to specific documents or trees.

See [additional network terms](tutorials/glossary.md) and the [architecture guide](architecture.md).

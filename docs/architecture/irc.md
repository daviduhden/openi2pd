<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Native IRC client

The development tree builds a standalone terminal client with
`I2PD_BUILD_IRC=ON`: wide-character ncursesw on Unix and the shared Win32
console/VT backend on Windows. `I2PD_WITH_OTR=ON` requests the separate
[OTRv3 adapter](otr.md). Missing provider packages leave protected messaging
unavailable. Core router initialization creates no IRC accounts, profiles or
connections. The `Irc` install component contains the client when it was
built. See the [Windows IRC guide](../user-guide/irc/windows.md).

## Local connection

```mermaid
sequenceDiagram
    participant App as i2pd-irc
    participant IPC as Router console
    participant Tunnel as IRC client listener
    participant Peer as I2P IRC service
    App->>IPC: APP-ROUTE irc local-port service-port destination
    IPC-->>App: Listener generation
    App->>Tunnel: Connect to IPv4 loopback
    App->>IPC: Repeat request on the same connection
    IPC-->>App: Current generation
    alt Same listener
        App->>Tunnel: CAP LS 302, NICK, USER
        Tunnel->>Peer: Filtered IRC over I2P streaming
    else Missing or changed listener
        App->>Tunnel: Close before registration
    end
```

`applications/RouteGuard.cpp` implements this check for both the IRC
and mail clients. The server requires one exact destination, service
port, local port, filter type and a live plaintext loopback listener.
The comparison never invokes the system resolver. A ticket identifies
a local listener incarnation. It confers no administrative authority and
cannot prove a remote nickname, address book mapping or user identity.
The operator can explicitly delegate listener verification to an
external router. There is no automatic transition to that mode.

## Session ownership

| Owner | Contract |
|---|---|
| `irc/Workspace.h` | Validate up to eight accounts, distinct labels, listener ports and profile paths. Bind each submission to the selected network, epoch, target, local nick, case mapping, policy, phase and fingerprint. |
| `irc/main.cpp` | Render bounded snapshots, edit one line, use a separate masked prompt for SMP shared secrets and request confirmation for changes to policy or trust. Never interpret incoming text as a command. |
| `irc/Runtime.cpp` | A single owner thread opens requested profiles before connecting. It polls sessions, checks the submitted selection again and publishes immutable snapshots. A bounded mailbox prevents an input backlog. |
| `irc/Tunnel.cpp` | Own a nonblocking loopback socket through `applications/LocalSocket` (POSIX or Winsock2), recheck route admission on connect and retire the socket after disconnect or cancellation. |
| `irc/Session.cpp` | Own registration, negotiated features (`cap-notify`, `message-tags` and the older supported extensions), deadlines, channels, queries, SMP command dispatch, outgoing frames and events. Discard old connection state before reconnecting. |
| `irc/Protocol.cpp` and `irc/Roster.cpp` | Decode borrowed fields while the line buffer is alive. Copy accepted data into bounded event or roster storage. Track case folding and channel prefixes. |
| `irc/Otr.cpp` | With a provider, manage private sessions and protected profile files within the application process using the shared private-storage backend (POSIX modes/descriptor locking or Windows DACL/reparse checks and `.openi2pd.lock`). Keep long-term and ephemeral keys out of the router. |

The network owner and renderer run in the same process. This arrangement
keeps terminal work off the router and separates provider initialization.
It does not enforce separate operating-system privileges between the
renderer, client socket and identity store. The ordinary router retains
its own network and filesystem authority.

## Android session

The [Android client](../user-guide/irc/android.md) shares `Session` with
the terminal but runs one network at a time. It has no provider for OTR.
The user must explicitly allow unencrypted private messages on each
connection. Changing the policy or route requires a new connection.

1. `IrcFragment` owns the controls and a claim on the activity's secure
   window. Leaving the foreground stops the client and retires its editor.
2. `IrcClient` binds a new instance of `IrcSessionService` through
   [bindIsolatedService](https://developer.android.com/reference/android/content/Context#bindIsolatedService(android.content.Intent,%20int,%20java.lang.String,%20java.util.concurrent.Executor,%20android.content.ServiceConnection)).
   The service checks its UID, Internet permission, caller and protocol
   before accepting an operation. It loads only the chat JNI library.
3. A background lane checks `app-route` through the local router before
   and after connecting to numeric IPv4 loopback. Only the application
   process holds that socket. The service receives neither the router
   control channel nor storage descriptors. The UI process can see
   the messages and already has the application's permissions.
4. `IIrcSession.exchange` carries the generation, sequence, completed
   write count, up to 4,096 incoming bytes and at most one reviewed
   command. `IsolatedSession` processes the read before comparing the
   command's conversation and selection. Its big-endian reply carries
   an `IR` marker, protocol version, phase, flags, sequence, selection,
   one length-prefixed line and an optional snapshot of at most 32 events.
   The Java decoder limits the whole frame to 65,536 bytes and rejects
   malformed input before writing. It checks each `PRIVMSG` or `NOTICE`
   against the reviewed verb, target, text, policy and current selection.
   The native session only accepts an acknowledgment for the entire
   preceding line. It refuses the command if input is incomplete or
   protocol traffic already occupies the output queue. A refusal never
   retries user text.
5. A changed binding, failed route check, bad reply, timeout or stopped
   view retires the connection. Releasing the isolated instance discards
   session state. The operating system, other clients and remote service
   can still retain information.

## Bounds and recovery

A network has up to 16 channels, 64 private query slots, 512 recent
events and 64 queued packets. SMP shared secrets are limited to 256 UTF-8
bytes, one active attempt per private conversation and a 120-second
deadline; the desktop UI enters them in a separate masked editor prompt
(shown as `****`) and never stores them in events or history. The client tracks up to 512 participants
per room and 2,048 in total. Partial IRC lines expire after 30 seconds.
Queued lines expire independently. Reconnect is opt-in. The delay
starts at two seconds and increases for at most five consecutive retries.

Local acceptance means the request reached the session. A disconnect
can still lose pending traffic. No conversation transcript is written
by the client. A terminal, peer, IRC server, swap or a local account with
access to the process can retain information. Treat snapshots and
diagnostics as sensitive.

Read the [user guide](../user-guide/irc/README.md) and
[compatibility table](../compatibility/irc.md) for available operations
and external limits.

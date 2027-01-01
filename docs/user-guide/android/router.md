<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Manage the router and connections

The [Android guide](../android.md#find-a-screen) maps the 4.3.0 screens to
the older 4.2.0 labels. Start on **Home**. If the router is stopped, tap
**Start** once and wait for the state to change.

## Read the status

| What you see | What to do |
|---|---|
| **Unknown** or **Starting** | Wait for the app to connect to the router service and receive a status report. |
| **Connected** | Check the peer count and **Tunnels**. Initial discovery can still be in progress. Each service also needs its own connections. |
| **Degraded** | Read the status detail. Check the device connection, clock and availability of client services under **Network**. |
| **Error** | Check the warning and recent **Logs** (**More → Monitoring → Logs**). A failed start and an unavailable status report need different recovery steps. |
| **Stopping** | Wait for **Stopped**. During a graceful stop the remaining time appears as transit tunnels drain. |

Peers are current connections. Known routers are entries in the local
network database, or netDb. A large database alone tells you little about
the route to a particular service. A dash means the display lacks a
measurement. Use **Customize metrics** to show, hide or move a metric card.
Select **Done** to return to Home.

## Connect an app

Use an app with its own proxy controls or native I2P support. A dedicated
browser profile helps keep cookies, accounts and history separate. Open
**More → Management → Settings → Client services** and compare the address
and port with these defaults. An update can retain different settings.

| Client | Service | Default address | Initial state |
|---|---|---|---|
| Browser with HTTP proxy support | HTTP Proxy | `127.0.0.1:4444` | Enabled |
| Application with SOCKS5 and proxy-side name resolution | SOCKS5 Proxy | `127.0.0.1:4447` | Enabled |
| Application that explicitly supports SAM | SAM | `127.0.0.1:7656` | Disabled |

1. Keep the listener on `127.0.0.1` for use on this device. Enable only the
   services you need. If OpenI2Pd asks for a restart, finish active work
   first. Check **Network → Client services** for the running state.
2. Enter the matching proxy type, host and port in the client. Configure it
   to pass names to the proxy and disable direct fallback for I2P
   destinations. Some apps send DNS queries or part of their traffic
   directly. Check the client's routing settings before use.
3. Open a known, trusted `.i2p` address. If it fails, check a second trusted
   destination and [troubleshoot the connection](recovery.md#connection-problems).
   Regular websites need a separate route. An outproxy operator can observe
   requests that leave I2P.

An application on the same device may also reach a loopback listener. Keep
sensitive services disabled when you do not use them. Publishing a transport
address under **Network** and exposing a proxy to the local network have
different consequences. Keep client listeners private. For more background,
see [connecting applications](../services.md).

## Check an address or mail tunnel

Open **More → I2P apps → Address book**, then **Search names** to inspect a
local entry. Before using **Add or replace address**, confirm the full
destination with the service owner through a trusted channel. Compare the
current entry with the proposed replacement. A changed mapping can direct
requests to another service.

Before enabling **I2P mail**, verify the Postman destinations on this device.
In **Mail tunnels**, review each local service separately. [Set up mail and
attachments](../mail/android.md) explains how to save, activate and remove a
tunnel. The client sends credentials through local ports 7660 for POP3 and
7659 for SMTP without an additional TLS layer. Leave mail disabled if either
destination is uncertain. Mail tunnel profiles use transient keys; drafts
are temporary and session-only, with no persistent mail cache or Sent
folder. Check the recipient and attachment before sending, and confirm
delivery before repeating an interrupted request.

For [IRC over I2P](../irc/android.md) (**More → I2P apps → IRC over I2P**),
review the I2P name and both ports. Saving a tunnel changes its
configuration. Connecting to the chat server is a separate action. Private
messages are off initially, the Android chat client has no OTR provider, and
it has no multi-network or background session.

## Manage tunnels

**Tunnels** shows how many inbound and outbound paths the router has built
and how many transit tunnels it carries for other routers. Those counts
change as paths expire and rebuild. Routine browsing through the HTTP proxy
needs no manually created tunnel.

Use **More → Management → Runtime administration → Client and server
tunnels** for a named service. A client tunnel lets an app connect to a
local port to reach a specific I2P destination. A server tunnel can publish
an existing local service to I2P.

1. Select **Create or edit tunnel**. Choose a unique name and the type that
   matches your service. For a client tunnel, supply a free local port, the
   trusted destination and its I2P port.
2. Review **Dedicated identity** and **Start when loaded**. Sharing an
   identity can link your services. A server needs prior authorization for
   its local port. Keep secrets out of public LeaseSet records.
3. Review the proposed change and save it. Open **Tunnel reload preview** to
   check which entries will be added, replaced or removed. Applying a
   replacement or removal can close existing connections.
4. Read **Tunnel reload results** and check the service state. If you see a
   pending request, let it finish before retrying. Use the individual
   **Start** and **Stop** controls to change the running state.

**Reload tunnels** on the **Tunnels** screen requests a reload directly. Use
the preview in **Runtime administration** when reviewing changes. Removing
a managed profile retains its stored keys.

## Understand the traffic chart

**Statistics** shows transfer rates, totals for the router session and
traffic carried for other routers. A rate is an amount per second. The
**Now** values can differ from the 15-second averages. The rates cover the
router as a whole, including traffic outside the torrent client.

Choose **1 min**, **5 min**, **15 min**, **1 h**, **6 h** or **24 h** for
the live chart. **Change chart interval** selects pages of 16 completed
samples from the router. The solid line shows downloads and the dashed line
shows uploads. Each point averages observations in its interval. The text
gives the mean, peak and sample count for each direction. A lone point can
represent a partially observed interval. Missing observations break the
line. A new session or long break can clear the live history. Choose a time
range to return to the live view. The optional [local archive](recovery.md#local-history)
adds longer periods.

## Settings and local files

In **Settings**, the router listening port displays automatic selection as
`auto`. Saving `auto` in any letter case writes `0`, which the native router
reads as automatic selection. A stored `0` or a legacy symbolic value
displays as `auto` again; leading zeros in a numeric port are removed on
display and save (for example, `04444` becomes `4444`). Values above `65535`
or non-numeric text are rejected.

For `reseed.zipfile`, enter only a local ZIP file path. An HTTPS URL belongs
to `reseed.file`, not `reseed.zipfile`.

## Stop or restart

Choose **Graceful stop** to let transit tunnels drain. You can choose
**Cancel graceful stop** while the countdown runs. Wait for **Stopped**
before replacing the app or moving data.

**Stop** interrupts active connections. **Restart** stops the router and
starts it again. **Exit** stops the router and closes the app. The
notification also offers stop controls. If you added the Quick Settings
tile, tapping it can start or stop the router directly.

Continue with [torrents and storage](transfers.md) or
[privacy and recovery](recovery.md).

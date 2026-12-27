<!-- See the LICENSE file at the top of the project tree for copyright
and license details. -->

# Connect applications and publish services

First check [router connectivity](getting-started.md). Choose the interface
your application understands. These are desktop defaults. Check your
[configuration](configuration.md) before assuming a listener is active.

| Application | Local endpoint | Setup |
|---|---|---|
| Web browser | HTTP proxy `127.0.0.1:4444` | Use a separate profile. Set HTTP and, for HTTPS sites, the CONNECT proxy to this listener. |
| SOCKS client | SOCKS `127.0.0.1:4447` | Use SOCKS5 with hostname resolution through the proxy so the application passes the full I2P name. |
| Native I2P client using SAM | TCP `127.0.0.1:7656` | Choose SAM in the client. Match its authentication and TLS settings to the router. |
| Ordinary TCP client with one fixed destination | A local port you select | Create a client tunnel as described below. |

Keep listeners on loopback. A proxy setting applies only to applications
that honor it. Disable direct fallback and prevent ordinary DNS queries for
I2P names. A working `.i2p` connection does not imply access to ordinary
Internet sites. An external exit service adds another party to the route.
To disconnect, restore the application's previous network settings.

## Read router status from the command line

For ongoing observation, use `i2pd-tui --watch-progress` with the same
account and directory options as the [interactive console](terminal-interface.md).
This works without an additional TCP listener.

If you already operate a private [I2PControl endpoint](configuration.md#i2pcontrol-interface)
and have the Perl client installed, use the following commands for a
one-time summary and a machine-readable query.

```sh
i2pdctl info
i2pdctl raw_info RouterInfo ClientServicesInfo
```

I2PControl is disabled by default. Keep it on loopback. The client
defaults to `https://127.0.0.1:7650/` and accepts self-signed certificates
without verifying the server identity. Supply `I2PCONTROL_PASSWORD`
through a private process environment. Never include a password in a URL
or paste the complete reply into a public report.

If connection fails, check the configured listener and port. For
authentication failures, check whether a stored credential supersedes
the configuration value. When automating, check both the exit status
and the expected JSON fields. See the [client reference](../tools/i2pdctl.md).

## Add a name you trust

The address book maps a local name to a public I2P destination. Different
routers can resolve a name differently. Verify the destination with its owner.

1. In [Destinations](terminal-interface.md) (`8`), press `a`. Enter the name,
   a space and the complete public destination in I2P Base64. A short
   `.b32.i2p` address cannot substitute for that field. Never paste private keys.
2. Check any replacement prompt before accepting. Refresh and compare the
   entry with your source. Use `d` to remove a mistaken entry or explicitly
   restore the previous destination.
3. For a list of names, `s` adds a subscription URL and `x` removes one.
   Review conflicting entries with `c`. Removing a feed is distinct from
   deleting imported records. Use `b` to block a name from subscriptions
   and `u` to unblock it.

For a service you own, select the public server in Services (`v`) and press
`p`. Share the public address with the intended users. RandomArt is a visual
comparison aid. Verify the full address before relying on it.

## Manage services in the console

Open Services with `v`. To configure a managed service, press `m`, enter
its name and follow the fields for its type. Check the loopback port,
I2P port, identity lifetime and start-on-load choice before confirming.
Refresh the list to check the result. Use `d` for the separate retirement
operation on a managed name. Keep a backup of persistent identities.

To act on several configured tunnels, mark rows with `b`, then use `+`
to start, `-` to stop or `R` to restart. Review the selection and check
the outcome for each service. Press `B` to clear the group. For a runtime
listener change, `k` accepts a service and state such as `sam OFF`. This
can disconnect clients. Check the current state before reversing it.

## Forward a local port

Back up `tunnels.conf`. Add a uniquely named section. Replace
`example.i2p` with a known destination and verify its I2P port first.

```ini
[example-client]
type = client
address = 127.0.0.1
port = 18080
destination = example.i2p
destinationport = 8080
```

Reload the tunnels from Status with `H`, review the changes and check Services.
Connect the local TCP application to `127.0.0.1:18080`. It should reach the
remote service on port 8080. The local listener can start even when the
remote destination is offline. If the port is occupied, pick another unused
local port and change both the client and the configuration.

## Publish an existing TCP service

Use a dedicated backend that is safe to expose to remote clients. Review
authentication, banners, application logs and outbound links first. A router
forwards data to the local backend, which may otherwise trust loopback clients.

```ini
[example-server]
type = server
host = 127.0.0.1
port = 8080
inport = 8080
keys = example-server.dat
```

Start the local service on port 8080. Apply the tunnel change, then inspect
the destination under Services. The key file preserves the address across
restarts. Protect it and back it up. Under delegated storage, provision the
key as required by the deployment before enabling the tunnel.

To withdraw the service, select it in Services and press `x`. Stopping it
closes live connections. Remove the section and reload to keep it disabled.
A sandbox may require a restart for newly configured paths. Retain the key
if you intend to resume at the same address. See [tunnel options](tunnels.md)
for HTTP-specific behavior, filters and shared destinations.

## Transfer a hosts file

Start the terminal client in a private working directory. On Destinations
press uppercase `I` to import a local file such as `hosts.txt`. Use a simple
filename ending in `.txt`, without a directory prefix. Review the counts of
new, duplicate, conflicting and blocked entries before confirming. Existing
names keep their destinations. Check duplicate new names carefully because
the last new mapping wins.

Press uppercase `E` to export. The filter `a *` selects all public entries.
Review the counts, confirm and choose a new filename. The client refuses
to overwrite an existing file. Transfers are bounded to 1 MiB and 2,048
records. Private entries and notes are excluded, so a hosts export alone
cannot restore the whole address book.

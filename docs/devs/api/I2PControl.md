<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: I2PControl.

Documents project documentation.

-->

I2PControl interface
=============

I2PControl is a local JSON-RPC administration interface. It is disabled by
default (`i2pcontrol.enabled=false`). The upstream interface is documented
in [I2PControl](https://geti2p.net/en/docs/api/i2pcontrol). The native service
supports HTTP POST over TLS or a platform local socket; keep it loopback-only
or protected by a non-default credential.

## Transport and credential limits

- HTTP POST requests use one decimal `Content-Length` and no
  `Transfer-Encoding`. Request headers are bounded to 1024 bytes and the JSON
  body to 65,536 bytes.
- The listener accepts at most 64 concurrent connections and holds at most
  128 authentication tokens, with 32 authentication attempts per minute.
- The native credential artifact uses PBKDF2-HMAC-SHA256, not Java's bcrypt.
  A legacy plaintext password migrates only when the native artifact is
  absent. A non-loopback listener with the default password is refused.

Requests specific to i2pd
-------------------------

### LocalDestinationInfo

Returns the leasesets a local destination knows about and the streams it has
open, so a service running several tunnels can tell how loaded each one is.

Request parameters:

| name        | description                                        |
|-------------|----------------------------------------------------|
| destination | address of a local destination, b32 or full base64 |

Addresses of the destinations created by tunnels are listed by
`ClientServicesInfo` with the `I2PTunnel` parameter.

Reply:

| name        | description                                                    |
|-------------|----------------------------------------------------------------|
| destination | address of the destination the reply is about                  |
| leasesets   | known leasesets: `address`, `type` (store type), `encType`     |
| streams     | open streams: `id`, `destination`, `sent`, `received` in bytes |

Both lists are arrays and stay arrays when there is nothing in them. If the
address is missing, malformed or does not belong to a local destination,
`error` is returned instead.

Request:

    {"id": 1, "method": "LocalDestinationInfo", "jsonrpc": "2.0",
     "params": {"Token": "1755381293",
                "destination": "ggffhzc7fnl2skhh6ubbxiynei6darp62l4hudb33tl6zvoj5mmq.b32.i2p"}}

Reply:

    {"id": 1, "result": {
       "destination": "ggffhzc7fnl2skhh6ubbxiynei6darp62l4hudb33tl6zvoj5mmq.b32.i2p",
       "leasesets": [{"address": "5xeoyfvtddmo5k3kxzv7b3d5risil6333ntqrr3yvx3yubz5tk3a.b32.i2p",
                      "type": "3", "encType": "6"}],
       "streams": [{"id": "4287608580",
                    "destination": "5xeoyfvtddmo5k3kxzv7b3d5risil6333ntqrr3yvx3yubz5tk3a.b32.i2p",
                    "sent": "611", "received": "519"}]},
     "jsonrpc": "2.0"}

## GetRate

Authenticated callers can query one of `bw.recvRate`, `bw.sendRate`
or the local extension `bw.transitRate` with `Stat` and a `Period` of
60000, 300000 or 3600000 milliseconds. The numeric `Result` is bytes
per second over the last closed interval. Empty intervals return zero.
Unknown names, duplicate operands and unsupported periods return
-32602. The service never registers names on request.

The same periods accept `tunnel.testSuccessTime` for the mean successful
tunnel test round trip in milliseconds. The local extensions
`netDb.queueAge` and `tunnel.queueAge` average the age of the oldest
queued message at each available sample in milliseconds. Empty queues
contribute zero. Unavailable observations do not enter the mean. As with
bandwidth, the RPC returns zero if the interval has no data. The TUI
and Android preserve the gap and display whole milliseconds.

The native producer measures aggregate byte deltas over actual elapsed
time. Java samples the bandwidth limiter. Compare steady rates and
units, allowing for different interval boundaries and smoothing. The
last 16 results per period live in memory. A counter reset or pause over
five seconds creates a gap. The desktop Status view cycles windows with
G and marks missing values with a dash.

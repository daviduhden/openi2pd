<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: tunnels.

Documents project documentation.

-->

I2P tunnel configuration
========================

Overview
--------

Use one uniquely named INI section per tunnel. By default the router
reads `tunnels.conf` from its data directory. A packaged service may
select a different file and an additional configuration directory.
Check [`tunconf` and `tunnelsdir`](configuration.md) before editing.
Place comments on their own line; anything after `=` is read as part of the
value, including a trailing `# comment`.

For a first tunnel, choose the matching task below:

| Goal | Section |
|---|---|
| Forward a local application to an I2P destination | [Client tunnels](#client-tunnels) |
| Publish a local HTTP or TCP service | [Server/http tunnels](#serverhttp-tunnels) / [Server/generic tunnels](#servergeneric-tunnels) |
| Run an I2P-only BitTorrent session | [Torrents tunnels](#torrents-tunnels) |
| Forward UDP or distribute a UDP stream | [UDP Tunnels](#udp-tunnels) |
| Add an extra HTTP or SOCKS proxy | [HTTP proxy](#http-proxy) / [Socks proxy](#socks-proxy) |
| Change tunnel key or LeaseSet behaviour | [Signature types](#signature-types) / [LeaseSet](#leaseset) |

Keep a backup of the tunnel files and keys before editing. Save changes,
preview or reload the configuration from the panel or service manager, and
check that the intended service is running. A reload replaces changed
listeners and closes their live connections.

Java 2.14.1 configuration import
--------------------------------

The tunnel parser accepts Java `TunnelController`/`TunnelConfig` field names
and `option.*` spellings in `tunnels.conf` sections and normalizes them to
native keys before validation. This is static configuration-import support
only: it does not convert private key files or other Java configuration and
has no recorded mixed native/Java runtime validation on this revision.

The normalized aliases are:

- `interface` becomes `address` for client listener types; `listenPort`
  becomes `port` for client listener types and `streamrclient`, or `proxyport`
  for `httpbidirserver`; `targetHost` becomes `host` for server backends or
  `address` for `streamrclient`; `targetPort` becomes `port` for server
  backends; `targetDestination` becomes `destination` for client destination
  types; `spoofedHost` becomes `hostoverride` for HTTP server types.
- `privKeyFile` becomes `keys` for server and non-Java client types, and on a
  Java client only when `persistentClientKey=true`. Otherwise a Java client
  keeps its native transient default and drops the field; `streamrclient`
  drops it. `sharedClient=true` becomes `keys=shareddest` on a Java client
  only when no mapped key file is present. `proxyList` becomes `outproxy` for
  `httpproxy`/`httpclient` and `connectclient`; SOCKS leaves its Java list
  unmapped rather than guessing an upstream port.
- Proxy authentication maps `proxyAuth`/`option.proxyAuth`,
  `proxyUsername`/`option.proxyUsername` and
  `proxyPassword`/`option.proxyPassword` to native `auth.*` keys for HTTP
  proxy, connect and SOCKS proxies. For HTTP proxy and connect, `true`/`basic`
  selects Basic and `digest` selects Digest with the fixed `I2P HTTP Proxy`
  or `I2P SSL Proxy` realm; SOCKS maps only the enabled flag and credentials.
  Disabling proxy authentication drops stale credentials. A hash-only Digest
  configuration stays enabled without plaintext credentials, so the native
  proxy rejects requests rather than falling back to an open listener. SOCKS
  `outproxyType` maps `connect` and `socks`/`socks5`/`auto` to native
  `connect` and `socks5`.
- `option.i2cp.destination.sigType` maps symbolic Java names or decimal codes
  0–11 to `signaturetype`. The generic Java options `i2cp.*`, `i2p.*`,
  `inbound.*`, `outbound.*`, `crypto.*` and `latency.*` lose the `option.`
  prefix, including `leaseSetOption.*`, `leaseSetClient.*` and other lease
  and streaming settings. The exact Java options `explicitPeers`,
  `trustedRouters`, `maxPosts`, `maxTotalPosts`, `postCheckTime`,
  `postBanTime`, `postTotalBanTime`, `rejectInproxy`, `rejectReferer`,
  `rejectUserAgents`, `userAgentRejectList`, `keepalive.i2p`, `i2pheaders`
  and `shouldBundleReplyInfo` are also normalized. `option.targetForPort.*`
  becomes `targetForPort.*`; per-port `option.spoofedHost.*` maps only for
  HTTP server types and `option.ipmapping.*` only for SOCKS.
- `option.useSSL`/`useSSL` accepts the usual boolean spellings. It maps to
  `ssl` for server backends and to `listentls` for `client`/`ircclient`.
  Enabling it for proxies, UDP, Streamr or other types without listener TLS
  fails closed; `false` is ignored for those unsupported types. DCC opt-in
  `option.i2ptunnel.ircclient.enableDCC` is consumed and ignored because the
  native IRC filters always refuse DCC/XDCC and never forward direct
  addresses or ports. Modifier options map by type: `enableUniqueLocal` to
  `enableuniquelocal` for server backends, `i2ptunnel.gzip` to `httpgzip`
  for HTTP server/proxy/connect, and
  `i2ptunnel.httpclient.sendUserAgent`/`disableAddressHelper` for HTTP
  proxy/connect; unsupported modifiers are consumed or left inert.
- `option.i2cp.delayOpen` and direct `i2cp.delayOpen` (case-insensitive key)
  normalize to `i2cp.delayOpen` and accept trimmed
  `true`/`false`/`yes`/`no`/`1`/`0`. `delayOpen=true` is supported only for
  TCP `client` and `ircclient` destinations; proxy, UDP client, Streamr and
  other tunnel types reject it fail-closed. For an exclusive private client
  destination, the listener binds immediately while tunnel-pool demand is
  suspended and keepalive/idle timers wait until the first local connection
  activates the tunnel. Shared or public destinations stay active with a
  warning, a bind failure rolls the suspension back, and stopping restores
  demand. A persistent-identity reload keeps the deferred state on the
  replacement listener; changing `delayOpen` while a listener is running is
  refused.

Equal aliases collapse to one value. Conflicting aliases or direct duplicates,
malformed mapped booleans or signature types, unsupported `delayOpen=true`
types and unsupported `useSSL=true` types reject the parse or reload without
echoing values. Unknown and residual unmapped options stay inert as native
keys and never create a direct IRC/DCC path.

Managed services
----------------

In Android runtime administration, choose **Create or edit tunnel**.
Enter a new name to choose a type or an existing name to edit a profile.
Review the identity and startup choices before saving. Removal applies to
the saved revision and ignores any unsaved changes in the form. Server
creation needs an authorized port in app-private storage. The UI cannot
grant that permission.

The daemon owns up to 128 profiles under its private data directory.
External INI sections stay read-only. Save writes a profile and cancels
any outstanding preview. Review a new reload to apply it or restart the
daemon. A successful save alone does not confirm that a port can bind.

Version 1 supports `client`, `ircclient`, `server` and `http`. Each uses
IPv4 loopback on a local port from 1024 through 65535. Specify a lower-case
I2P name or canonical b32 address for clients. Servers always use a
dedicated persistent identity. To authorize a local backend for publication
create `managed-server-ports` in the data directory with one decimal port
per line, LF separators and private permissions (0600 on POSIX). Only
list services intended for public access. Never authorize a control
listener. Stop the service before withdrawing its port authorization.

Each `managed-<id>.profile` contains one canonical record without
a trailing newline. The fields are separated by a vertical bar.

```text
v1|id|revision|name|type|localPort|i2pPort|destination|dedicated|startOnLoad
v2|id|revision|name|type|localPort|i2pPort|destination|dedicated|startOnLoad|sessions|inHops|outHops|inQty|outQty|auxPort|tls
v3|id|revision|name|type|localPort|i2pPort|destination|dedicated|startOnLoad|sessions|inHops|outHops|inQty|outQty|auxPort|tls|maxTotalPosts|maxPosts|postCheckTime|postBanTime|postTotalBanTime|records
v4|id|revision|name|type|localPort|i2pPort|destination|dedicated|startOnLoad|sessions|inHops|outHops|inQty|outQty|auxPort|tls|reduceSeconds|suspendSeconds
```

Existing v1, v2 and v3 profiles remain readable. Saving an edit can upgrade
the reviewed profile. Back up before upgrading. An older router cannot
load an unknown version and the current writer refuses a downgrade.
Use 1–1024 sessions per TCP listener,
1–7 inbound and 1–8 outbound hops, and 1–16 tunnels per direction.
Changing an active identity's pool can require a cold start.

Version 4 extends v2 for TCP clients and proxies. Choose two idle
thresholds in seconds, measured from the same last activity. Each
accepts 30–86400 or 0 to disable that phase. Suspension must follow
reduction when both are enabled. For example, `120|600` reduces the
target to one tunnel per direction after two minutes and suspends
building after ten. Activity restores demand without changing identity.
Shared destinations stay active. The TUI and Android show effective
demand on running services with an enabled policy. Save and apply a
reviewed reload to activate changes. The maximum record size is 320 bytes.

Version 3 is available to dedicated `server`, `irc`, `http` and
`httpbidirserver` tunnels. For HTTP services set the aggregate and
per-origin POST/PUT quotas to 0–65535. Zero disables the corresponding
quota. Choose a 1–86400 second window and 0–86400 seconds for each hold.
Other server types must keep the five default values
`6|0|60|1200|0`. The counters stay local. The per-origin limit uses
the authenticated I2P identity.

**Service records are public.** Leave `records` at `-` to publish none.
For example, `_http._tcp=80,service=web` sets `i2cp.leaseSetOption.0`
and `i2cp.leaseSetOption.1` in order. Never enter private labels,
credentials or local addresses. Each key and value must be nonempty.
Use ASCII letters, digits, dot, underscore or hyphen. Values can also
contain a colon. The editor accepts up to ten unique keys, 255 bytes per
pair and 640 bytes including commas. Reserved and credential-like key
names are rejected. The complete v3 record is limited to 1024 bytes.

A live identity keeps its original signed publication policy.
Restart the router after changing or clearing the records on an active
destination. Reload alone cannot replace that policy. Older published
LeaseSets can remain visible until expiry.

The additional proxy types `socks`, `socksirc`, `httpproxy` and
`connectclient` use I2P port zero and destination `-`. The new server
types `irc` and `httpbidirserver` require a dedicated identity. The
latter also exposes a proxy sharing that identity. Choose a distinct
second loopback port for that proxy or the `streamrserver` source.
Other types use zero for this field. Streamr requires port authorization
in both directions. Use one session and transient identity for
`streamrclient`, up to ten and dedicated identity for `streamrserver`.
Restart to replace an active persistent Streamr server.

TLS defaults to `off`. Only client and IRC client support `listener`.
TCP server types support `system` for backend TLS. Verify certificate
availability before applying the reload.

The daemon assigns 32 lowercase hex digits and increments the revision
after each save. The name uses 1–64 ASCII letters, digits, underscores
or hyphens. Server destinations use `-`. Both switches use `0` or `1`.
The name, type and identity choice are immutable. Dedicated profiles
use the native private key format in `managed-<id>.identity`. These files
must stay private. Back up profiles and identities together. Never edit
or copy them while running. The daemon requires exclusive directory
ownership. If a save fails during replacement, restart and inspect the
persisted revision before retrying. An interrupted creation may leave an
unreferenced identity. It is never reclaimed automatically.

Retirement persists the exact marker `retired-v1` in the managed profile
before stopping the service. It requires the complete reviewed record
including its ID and revision. The identity file stays untouched, even
if another service references it. A new service using the same display
name gets a new ID and a fresh identity. Stopping a service alone keeps
its profile and configured startup behavior.

An unconfirmed retirement blocks further profile writes and tunnel
reloads until restart. The service stops unless the configured storage
backend can still read the exact earlier revision. Restart and inspect
the recovered profile inventory before deciding whether to retry.

Address-book identity changes
-----------------------------

A tunnel resolves the primary destination only. Changing the primary
links activity to a different I2P identity. Verify the proposed name and
identity independently before approving a change. Signed subscription
records use Java HostTxtEntry ordering and require a date within the last
seven days, allowing five minutes of clock skew into the future. Earlier
signed expiration dates take precedence. Malformed or unsigned actions
are discarded. The legacy `#!action=delete` exception requires the original
source and current destination. Pending approvals expire and are lost on
restart. A signed `adddest` needs both signatures and explicit approval.
A name can hold seven alternatives. Select a primary explicitly before
removing the old identity. Remove all alternatives before deleting a name.

The first alternative upgrades `addressbook/addresses.csv` in place.
Version 2 starts with `#openi2pd-addressbook-v2`, retains each legacy
`name,label` row for the primary and follows it with ordered `#alt label`
rows using bare base32 hashes. The final `#end digest` holds the I2P
base64 SHA-256 checksum over the preceding bytes including LF endings.
It detects damage and supplies no authentication. The index is limited
to 32 MiB. Older releases read only primaries and lose alternatives on
rewrite. The optional hosts.txt export includes only primaries.

Before a changed version 2 index is written, the service saves its
previous index privately as `addresses.csv.previous`. This backup can
retain deleted names. A damaged index disables the address book. To
recover, stop the router, preserve both files and inspect the backup for
removed identities or obsolete bindings before restoring it as
`addresses.csv` with private permissions. The backup covers the index
only. Identity files, deletion patterns, feed origins and exports are
replaced separately. Use a consistent data-directory backup for a full
restore. A failed write can leave stricter feed rights or unused
identity files.

Tunnel types
------------

Section type is specified by the *type* parameter.

**Client Tunnels**

Type          | Description
------------- | --------------------------------------
client        | Client tunnel to remote I2P destination (TCP)
socks         | Custom Socks proxy service to use I2P with
ircclient     | Filtered plaintext IRC client using a TCP tunnel destination
socksirc      | Filtered plaintext IRC via SOCKS CONNECT to I2P host names
httpproxy     | Custom HTTP proxy service to use I2P with
connectclient | HTTP proxy restricted to CONNECT with an explicit destination port
udpclient     | Forwards local UDP endpoint to remote I2P destination
torrents      | BitTorrent over I2P tunnel with optional loopback JSON-RPC

For a dedicated `httpproxy` tunnel, `browserreuse = true` enables an
experimental browser connection profile. The default is off. Use it only
for direct I2P HTTP/1.1 GETs to servers with status 200 and a single
Content-Length. Other responses on this path, including chunked replies,
close the connection. Each request is authenticated independently and
opens a fresh I2P stream. Reuse requires the same host, port and resolved
I2P identity. The browser socket carries at most eight requests and an
8 MiB combined request-header and response budget. Header waits are
limited to 30 seconds and the full response to 60 seconds. There is no
pipelining. New connections retain the regular Upgrade and CONNECT paths.
Browser reuse can correlate visits. Keep it disabled unless you need it
for a trusted site and understand that correlation.

For a custom `httpproxy`, `http` or `httpbidirserver` section, set
`httpgzip = true` to opt into I2P HTTP content coding. The built-in
proxy uses `httpproxy.httpgzip`. Both default to false. This is separate
from Streaming compression. On a paired server the setting covers the
server response path, not the paired browser proxy.

Use `httpgzip` only for public resources. Compression can expose size changes
and the offer identifies a client capability. The proxy advertises
`x-i2p-gzip` only for direct, single-use I2P GETs without query strings,
authentication, cookies, ranges or upgrades. CONNECT, outproxies and
browser reuse never negotiate. The server requires an explicit positive
offer, status 200, text, JavaScript, JSON or XML, public cache policy
and a fixed body of 1300 bytes through 48 KiB. Existing encodings,
private responses, no-transform and Set-Cookie prevent compression.
Only smaller results use the coding.

Java I2P uses the original body length. The receiving proxy verifies
one gzip member before writing any decoded bytes. It accepts at most
516 KiB of input, 512 KiB of output and an expansion of 256 times
the input plus 16 KiB. A chunked representation must contain simple
chunks with no extensions or trailers. The proxy restores one exact
Content-Length and closes the connection. Corrupt, excessive or
ambiguous coded responses close without a plaintext retry. At most
16 filters can hold body storage at once across the process.

The `connectclient` profile accepts the same listener, authentication and
outproxy settings as `httpproxy`. It disables address helpers and requires
the exact CONNECT method with an explicit port. A supplied Host header
must match the authority including the port. Requests with HTTP body
framing, Expect or Upgrade are rejected. Keep the listener on loopback.
The resulting byte stream is opaque and can carry protocols beyond TLS.

For plaintext IRC use `type = ircclient` with the usual client fields or
`type = socksirc` with SOCKS listener settings. Keep the listener on loopback.
SOCKS IRC requires a named I2P destination and a nonzero port. It disables
outproxies, resolution hints and UDP. Both profiles preserve the username,
real name and a numeric `USER` mode. They replace a nonnumeric host field,
remove the second `PING` argument and substitute generic departure text.
Use a pseudonym in each identity field. The filter allows `CAP`, `PASS`,
`AUTHENTICATE`, a subset of IRCv3 tags and CTCP `ACTION`. It suppresses
DCC and other CTCP requests. Only complete lines of up to 510 bytes
including tags are forwarded.
A partial line or pending local write times out after about 30 seconds.
Connections close after 12 hours or above 240 outgoing or 4096 incoming
lines per minute. Text you type and nicknames can still identify you.
These profiles do not support end-to-end TLS. A generic tunnel carrying
encrypted IRC cannot filter its contents.

The [optional terminal client](irc/README.md) requires a dedicated
`ircclient` listener for a native route check. The `client` example in
`contrib/tunnels.conf` provides an unfiltered stream.

**Server Tunnels**

Type          | Description
------------- | --------------------------------------
server        | Generic server tunnel to setup any TCP service in I2P network
http          | HTTP server tunnel to setup a website in I2P
httpbidirserver | HTTP server paired with a loopback proxy on the same I2P destination
streamrserver | Loopback UDP producer with signed subscriber control
streamrclient | Streamr subscriber forwarding raw payloads to a loopback player
irc           | IRC server tunnel to setup IRC server in I2P
udpserver     | Forwards traffic from N I2P destinations to local UDP endpoint
torrents      | BitTorrent over I2P tunnel with optional loopback JSON-RPC


Signature types
------------

Parameter `signaturetype = <code>` in a tunnel config.

Available signature types:

Type                                 | Code | Comment
------------------------------------ | ---- | -----------
DSA-SHA1                             | 0    | Deprecated
ECDSA-P256                           | 1    | *None, actively used*
ECDSA-P384                           | 2    | *None, actively used*
ECDSA-P521                           | 3    | *None, actively used*
RSA-2048-SHA256                      | 4    | Deprecated
RSA-3072-SHA384                      | 5    | Deprecated
RSA-4096-SHA512                      | 6    | Deprecated
ED25519-SHA512                       | 7    | **Default**
*ED25519ph-SHA512*                   | 8    | Not implemented
GOSTR3410-A-GOSTR3411-256            | 9    | Not compatible with Java router
GOSTR3410-TC26-A-GOSTR3411-512       | 10   | Not compatible with Java router
RED25519-SHA512                      | 11   | For keys blinding (encrypted LeaseSet)

For a `server`, `http` or `irc` tunnel that publishes an encrypted
LeaseSet2, use `signaturetype=11` (RedDSA) and `i2cp.leaseSetType=5`.
Publication and connecting to a blinded address are separate operations.

Setting `i2cp.leaseSetSecret` publishes a secret-blinded b33 address
(FLAG_SECRET) whose daily key and store hash depend on that secret. The
client must use the same secret and supply it through I2CP BlindingInfo
(missing or empty material fails closed). There is no automatic rotation:
changing the secret changes the address and store key, and existing
destinations require a restart to republish. Keep the value out of logs
and shared tunnel files; prefer the configuration file over command-line
arguments, and pass a secret file to `b33address`, `b33offlinekeys` or
`keyinfo -b` with `--secret-file`.

LeaseSet
------------

Available LeaseSet **types** (parameter `i2cp.leaseSetType = <code>` in a tunnel config):

Type        | Code | Comment
----------- | ---- | -----------
OLD         | 1    | Deprecated
STANDARD    | 3    | **Default**
ENCRYPTED   | 5    | Encrypted LeaseSet. Hiding information from floodfill
META        | 7    | Not implemented

*0, 2, 4, 6 types are reserved for routers (RouterInfo types).*

Available LeaseSet **encryption** types (parameter `i2cp.leaseSetEncType = <comma-separated codes>` in a tunnel config):

Type                                 | Code | Comment
------------------------------------ | ---- | -----------
ELGAMAL                              | 0    | Legacy
ECIES_P256_SHA256_AES256CBC          | 1    | Not compatible with Java router
*ECIES_P384_SHA384_AES256CBC*        | 2    | Not implemented
*ECIES_P521_SHA512_AES256CBC*        | 3    | Not implemented
ECIES_X25519_AEAD                    | 4    | **Default**
ECIES_MLKEM512_X25519_AEAD           | 5    | Post quantum. Requires OpenSSL >= 3.5.0
ECIES_MLKEM768_X25519_AEAD           | 6    | **Default**. Post quantum. Requires OpenSSL >= 3.5.0
ECIES_MLKEM1024_X25519_AEAD          | 7    | Post quantum. Requires OpenSSL >= 3.5.0

Client tunnels
--------------

Mnemonic: we can connect to someone as client

Each client tunnel must contain a few mandatory parameters, along with some optional ones.

Here is an example of a client tunnel:

```ini
[irc-out]
type = client
address = 127.0.0.1
port = 6668
destination = irc.ilita.i2p
keys = irc.dat
```

Omit `keys` to request a fresh identity. Names beginning with the
literal prefix `transient` also select a temporary identity. Use
`shareddest` to request the router's shared client destination.
Reusing a key file can also link activity across services.

For a persistent identity use a private regular file with one link.
Keep the parent directory private and protect its backups. The ordinary
tunnel key reader accepts 1 through 65,536 bytes and requires a complete
record. A link, permission error, empty file or invalid record prevents
the configured identity from loading. In direct storage mode, first use
of a missing file creates it without replacing a concurrent writer.
Provision an existing file when using delegated storage. Managed
profiles use separate, limited identity slots. A proxy with an unreadable
configured key does not silently switch to a different identity.

Optional parameters:

Parameter           | Description
--------------------|--------------------
address             | Local interface tunnel binds to, '127.0.0.1' for connections from local host only, '0.0.0.0' for connections from everywhere. (default: 127.0.0.1)
port                | Port of client tunnel.
signaturetype       | Signature type for new keys. RSA signatures (4,5,6) are not allowed and will be changed to 7. (default: 7)
cryptotype          | Crypto type for new keys. Experimental. Should be always 0
destinationport     | Connect to particular port at destination. 0 by default (targeting first tunnel on server side for destination)
keepaliveinterval   | Send ping to the destination after this interval in seconds. (default: 0 - no pings)
i2cp.delayOpen      | Java `option.i2cp.delayOpen` alias (default: false). For `client`/`ircclient` only, bind the local listener immediately but keep an exclusive private destination's tunnel pool suspended and defer keepalive/idle timers until the first local connection. Shared or public destinations stay active. `delayOpen=true` is rejected for proxies, UDP, Streamr and other types.
keys                | Keys for destination. When same for several tunnels, will be using same destination for every tunnel.
name                | Stable tunnel name used by the TUI/Android start/stop verbs. Defaults to the INI section name; duplicates are rejected at load.
enable              | Permit startup when `startOnLoad` also allows it. Defaults to `true`.
startOnLoad         | Start on load when `enable` is also true. Defaults to `true`.
filterDefinition    | Native access filter: `default=allow|deny;explicit allow|deny <b32|*.*.*.*|*>;file allow|deny <absolute-path>;record allow|deny <threshold>`. First match wins; a denied SYN is rejected before it reaches the acceptor. `record` counters are memory-only.
limitAction         | Use `drop` for silence, `reset` for one signed RESET, `http` (429), `http503` (503) or a bounded custom HTTP/1.x response on HTTP server tunnels. Access-list and blacklist denials are always silent regardless of this option; filter denials follow the effective `limitAction` with `Retry-After: 0`; unknown or absent values select silence for filter denials and RESET for streaming limits.
targetForPort.<port>| Route an accepted stream whose local port is `<port>` to a different target `host:port` (up to 16 mappings). Ports 443/22 without a mapping are reset, so an HTTP tunnel never forwards TLS to the plaintext target by mistake.
spoofedHost.<port>  | `Host:` header override for that local port (falls back to `hostoverride`).
defaultacceptor     | Allow this tunnel to take the destination-wide (port 0) acceptor. Off by default; a port-specific tunnel must not receive traffic for other ports.
rejectInproxy       | Reject requests carrying `X-Forwarded-For`/`Via` with 403. (default: false)
rejectReferer       | Reject requests that carry a `Referer`. (default: false)
rejectUserAgents    | Boolean enabling user-agent filtering (default: false). The previous native list-only value is still accepted when it is neither `true` nor `false`.
userAgentRejectList | Comma-separated, case-insensitive user-agent substrings rejected with 403 when `rejectUserAgents=true`; the special `none` token also rejects a missing User-Agent.
postMax             | Legacy aggregate alias for `maxTotalPosts`; zero disables the quota.
maxTotalPosts       | Aggregate POST/PUT requests per window (default 0, disabled). Throttling is enabled only when `maxTotalPosts` (or legacy `postMax`) or `maxPosts` is configured.
maxPosts            | Requests per authenticated I2P destination per window (default 0, disabled). Missing identities and new origins beyond the 4096-entry cap receive 429 when enabled.
postCheckTime       | Window length in seconds, 1–86400 (default 300).
postBanTime         | Peer hold after exceeding maxPosts in seconds, 0–86400 (default 1200).
postTotalBanTime    | Tunnel hold after exceeding the aggregate limit in seconds, 0–86400 (default 600). A zero hold still enforces the window.
gzip                | Turns internal compression off if set to false. (default: false)
connecttimeout      | Sets the connection timeout for client-side tunnels. (default: 0, in seconds)
matchtunnels        | Enables matched-tunnel destination behavior (for sharing/aligning tunnels with the same destination). (default: false)
destination         | The I2P destination /hostname.
datagramversion     | UDPClient tunnels only! Sets the I2P datagram protocol version (1-3). (default: 3)

So, given the example above, if you connected to 127.0.0.1:6668 on localhost, i2pd would tunnel that connection to irc.ilita.i2p.

HTTP server-tunnel request filtering (`rejectUserAgents`, `rejectInproxy`,
`rejectReferer`) and POST throttling are evaluated for each request header,
including subsequent sequential HTTP/1.1 keep-alive requests. The HTTP state
machine parses one bounded request header at a time, opens a fresh backend for
every request with a forced `Connection: close` (except an accepted upgrade),
and retains coalesced or pipelined bytes in a bounded pending buffer (16 KiB)
that is never forwarded raw. Pipelined bytes are parsed only after the
preceding response drains. Response completion and reuse follow
Content-Length/chunked framing, bodyless HEAD/status rules and connection
eligibility; gzip responses close instead of reusing the connection. A
connection is capped at 100 requests with 15 s first-header, 130 s keepalive
header, 60 s response-header and 300 s I/O-idle deadlines, plus bounded
backend/client queues. Upgrades forward raw bytes only after a validated 101
response. The same filtering and quota checks apply to later keep-alive
requests on the connection.

For the Java interval subset, prefix the definition with `java-v1:`.
For example, `filterDefinition=java-v1:15/5 default` denies the 15th
attempt by one peer within five seconds, including the exact boundary.
Denied attempts also count. Separate rules with semicolons. Use
`allow`, `deny` or `N/S` followed by `default` or by `explicit` and
one canonical lowercase destination hash ending in `.b32.i2p`. The
first explicit match wins. A missing default permits other peers.

The importer accepts up to 256 explicit rules, 0 to 256 attempts and
1 to 86,400 seconds. Zero and one both deny every attempt.
One rule may use the fixed list, for example
`filterDefinition=java-v1:deny default;3/5 file tunnel-filter.b32`.
Place one canonical destination hash with the suffix per line in
the private data-directory file (16 KiB maximum). Blank lines and
lines starting with # are ignored. Supply at least one entry.
The reload preview includes the expanded rules. Invalid data
rejects the reload before replacement. Arbitrary paths and recorders
are unavailable in java-v1. No peer history is written to disk.
Up to 4,096 timed histories are retained per filter. When full, new
timed peers are denied until space expires. The authenticated SYN
is checked before updating the counter and again on admission.

Both startup and reload accept up to 256 files, 4 MiB of INI input
including growth from imported filters, and 1,024 sections including
managed services. Count the main file and every fragment whose name
ends in `.conf`, including hidden files. Keep backup copies outside
that selection. An empty regular file is valid. An unreadable selected
file, a broken link, a pipe, an embedded NUL or a size violation can
prevent startup. Stop writing the file before requesting a reload.

At startup a syntax error triggers a second parse of the same bytes,
one section at a time. Check the warning count and the list of active
services. Correct the invalid section and preview the changes. Reload
requires every selected file to parse successfully.
Use one value per switch. `enable`, `startOnLoad`, `isolatedstorage`
and `rpcauth` accept `yes`, `true` or `1` to enable and `no`, `false`
or `0` to disable. Letter case does not change these values. Correct
invalid or duplicate switches before retrying. Avoid editing files
between the initial platform check and activation.
A syntax error, invalid filter or duplicate administrative name keeps
the current services. The daemon compares each named section in field
order. Unchanged services keep their connections, counters and manual
start/stop state. The global proxies and address book stay running.
An explicit `sslca` forces replacement to pick up trust-file changes.

Each changed service is prepared separately. Activation closes its old
connections and resets interval history. On startup failure the daemon
tries to restart the previous service and reports recovery failure if
that listener could not return. Inspect the service state before retrying.
A failure prevents pending removals. Other successful replacements stand.
An accepted start does not confirm later DNS or network reachability.

Restart the daemon for changes to torrent sections, service types,
persistent Streamr producers, destination-wide options on reused keys
or a key file replaced under an unchanged name. To rename a service on
the same endpoint, remove it in a separate reload before adding the new
name. Keep the key file to preserve its identity.

With `limitAction=http`, an HTTP server tunnel may answer a signed
connection attempt refused by the Streaming limits with a single signed
SYN+CLOSE containing a Java-compatible HTTP 429 response. The 429 body is
the Java denial page; `Retry-After` is derived from the rejection reason
(60/3600/86400 seconds for the minute/hour/day throttle and 120 for the
concurrent-stream cap, omitted when no retry interval applies). This reveals
service availability. It never opens a backend connection. Filter denials,
recently closed IDs and attempts beyond eight per minute per streaming
listener remain silent. The budget is shared across peers; at most two
replies per authenticated destination are allowed in that window. A
per-peer over-limit counter drops the connection after three such replies.
Ports 22 and 443 use the reset path instead of an HTTP reply. `http503` is a
native extension using Service Unavailable; `limitAction` also accepts one
bounded custom HTTP/1.0 or HTTP/1.1 response (at most 1024 bytes with a
`\r\n\r\n` terminator and Java `\r`/`\n` escapes, raw controls rejected).

Server/generic tunnels
----------------------

Mnemonic: we serving some service to others in network

Here is an example of a server tunnel:

```ini
[smtp-in]
type = server
host = 127.0.0.1
port = 25
keys = smtp-in.dat
```

If *keys* is empty, transient keys will be created on every restart. If the *keys* file is not found, new keys will be created and stored into the specified file.

Destination address from *keys* file will be loaded and the LeaseSet of address will be published.
The server tunnel must use its own destination such as host 127.0.0.1 and port 80.

The *port* is (non-I2P) TCP listening port on IP host that the listening local destination gets connected to.

This tunnel type should be used for any protocol other than HTTP, even HTTP with SSL encryption (HTTPS).

Optional parameters:

Parameter           | Description
--------------------|--------------------
host                | IP address of server (on this address i2pd will send data from I2P)
port                | Specifies the actual local TCP/UDP service port that incoming I2P streams are forwarded to.
inport              | (non-TCP/non-UDP) I2P local destination port that a server tunnel listens on within the I2P network. (default: same as *port*)
accesslist          | List of comma-separated of b32 address (without .b32.i2p) allowed to connect. Everybody is allowed by default
whitelist           | Alternative to `accesslist` for allowing inbound connections.
gzip                | Turns internal compression off if set to false. (default: false)
signaturetype       | Signature type for new keys. (default: 7)
cryptotype          | Crypto type for new keys. Experimental. Should be always 0
enableuniquelocal   | If true, connection to local address will look like 127.x.x.x where x.x.x is first 3 bytes of incoming connection peer's ident hash. (default: true for ipv4 and false for ipv6)
address             | IP address of an interface tunnel is connected to *host* from. Usually not used
keys                | Keys for destination. When same for several tunnels, will be using same destination for every tunnel.

Server/http tunnels
-------------------

*http* tunnels are configured just like regular server tunnels, except the 'Host:' field
must be assigned to the address provided in configuration. i2pd will also resolve it if necessary.

Use `type = httpbidirserver` only if you intend every proxy request to
be linkable to this public server. Set `shareidentity = true` explicitly
and supply `proxyport` in 1..65535. Use a dedicated key file or
`transient`. The shared router destination is refused. The local proxy
binds to 127.0.0.1 only, inherits `httpproxy.auth.*`, and has neither an
outproxy nor an address helper. Without authentication any local process
can act through the server identity. Do not expose this port through a
different tunnel or a forwarding rule. Its port must differ from the
server backend and every mapped backend. A bind error prevents incoming
service. Administrative stop closes the pair.

Here's an example of an http tunnel:

```ini
[http-in]
type = http
host = 127.0.0.1
port = 80
keys = our-website.dat
```

Optional parameters:

Parameter           | Description
--------------------|--------------------
hostoverride        | Value to send in 'Host:' header, default: the same as *host* parameter
ssl                 | Require authenticated TLS 1.2 or newer to the upstream service. Default is false.
sslca               | Optional absolute path to a PEM bundle of trusted CA certificates, replacing the provider defaults for this tunnel. Requires `ssl = true`.
i2pheaders          | Add X-I2P-* headers to HTTP requests. (default: true)
keepalive.i2p       | Allow sequential HTTP/1.1 keep-alive requests on one I2P stream (default: true). Each request still opens a fresh backend and policy is applied per request.

### Optional local mail client

`-DI2PD_BUILD_MAIL=ON` adds `i2pd-mail` to a Unix build with
ncursesw available or to a native Windows build using the shared console
backend. Run it in a UTF-8 terminal from a build or the optional `Mail`
component. The router runs without it. The client follows the local
Postman ports used by I2P Java SusiMail. Windows private files require
protected NTFS ACLs; see the [Windows mail guide](mail/windows.md).
Configure two client tunnels in `tunnels.conf` before using it.

```ini
[mail-receive]
type = client
address = 127.0.0.1
port = 7660
destination = pop.postman.i2p
destinationport = 110

[mail-send]
type = client
address = 127.0.0.1
port = 7659
destination = smtp.postman.i2p
destinationport = 25
```

**Only use these ports on a trusted host.** Check the two destination
mappings against trusted addresses and verify that the intended tunnels
own both listeners. Another local process could listen on an unused
port. Loopback and a successful protocol greeting cannot authenticate
the listener. POP3 USER/PASS and SMTP AUTH LOGIN carry recoverable
credentials through those tunnels to the mail provider. There is no
additional TLS layer. [Optional OpenPGP](mail/openpgp.md) protects
selected message content. No mail credentials are sent through
administrative IPC. The program disables core dumps,
asks for a password per operation and has no credential file or logs.

An independent IMAP provider needs a separate tunnel. Use this example
only with a provider that explicitly supports IMAP over I2P on port
143. Replace `imap.example.i2p` with the destination you verified with
that provider. Leave the section out for Postman POP3.

```ini
[mail-imap]
type = client
address = 127.0.0.1
port = 7661
destination = imap.example.i2p
destinationport = 143
```

The local port identifies the listener. It provides no evidence of
the identity of the remote service. Keep the two accounts' passwords
separate. To remove an unused listener, remove just its section and
reload the tunnel configuration.

Run as the same user as the local router. The client checks each
listener before and after connecting. A missing listener or a changed
route stops the operation. See the [mail guide](mail/terminal.md) or
[Windows mail guide](mail/windows.md) for accounts, mailbox selection,
private attachments, sending and recovery after an uncertain SMTP reply.
See the [compatibility table](../compatibility/mail.md) for differences
from SusiMail.

### Sharing a server address

Select a server in the TUI services list and press `p` to see its complete
public Base32 address. Press Esc to return. Android shows selectable text
and can generate a QR code locally on request. Only the public
`.b32.i2p` address is encoded. Anyone who sees the code can read that
address, so keep private services out of screenshots.

### Protecting a local client tunnel with TLS

For an INI `client` or `ircclient` section, set `listentls = true` to
require TLS 1.2 or newer before opening an I2P stream. Omit the option
for existing plaintext listeners. Only literal `true` and `false` are
accepted. The default listener remains loopback. Keep that boundary
unless an independent access policy protects the port. TLS here
authenticates the local server to the application. It does not require
a client certificate or protect the remote application beyond I2P.

Provision an unencrypted PEM key in `tunnel.key` and a matching PEM chain
in `tunnel.crt` in the data directory. All participating listeners use
this fixed pair. Limit the key to 16 KiB and the chain to 64 KiB. Restrict
both to the service account (0600 on POSIX). A missing or invalid pair
prevents activation. Configure clients to verify the chain and the
listener hostname or IP address. A handshake has 15 seconds and an
established TLS write has 60 seconds. There is no plaintext retry.

Replace both files before previewing and applying a reload. Explicit
`listentls` sections are reloaded even when the INI text is unchanged.
Check the result for each listener. Failed replacement can leave the
previous listener active on its previous certificate.

### Migrating server tunnels to verified TLS

For `server`, `http` and `irc` tunnels with `ssl = true`, the configured
`host` or the selected `targetForPort` host must match the backend
certificate. DNS targets send that name as SNI. IP literals require a
matching IP subject alternative name, including loopback addresses.
`hostoverride` and `spoofedHost` affect HTTP only.

Before upgrading, provision a certificate for each backend. If the
certificate covers a DNS name, configure that name as the target and
ensure it resolves locally as intended. For a private CA, set `sslca`
to a trusted, administrator-controlled certificate bundle readable
under the service sandbox. An unavailable trust file prevents startup
of that tunnel. A failed or timed-out TLS handshake closes the connection
without sending application data or retrying over plaintext. Reloading
a changed TLS section or an explicit trust bundle replaces its
connections, so plan for reconnects.

Select the server under Services and press `c` in the TUI, or choose
**Backend TLS** in Android runtime administration. The display shows
whether TLS is enabled, which trust store is used and the last connection
result for this configuration. Name or IP mismatches, invalid dates and
other chain errors are distinct. A port mapping shares this result with
other mappings on the same server. Reading it does not initiate a connection
or reveal a certificate, CA path or backend address.

Server/IRC tunnels
-------------------

A server tunnel accepts connections from I2P and forwards them to an
IRC daemon. Choose how the daemon receives a hostname for each peer.
The default rewrites the hostname in `USER`. Configure `WEBIRC` only
when the daemon authenticates the tunnel and trusts the supplied host.

Optional parameters:

Parameter               | Description
------------------------|--------------------
ircserver.method        | IRC hostname method: `user` (default, rewrite the USER hostname) or `webirc` (prefix one WEBIRC command). Invalid values fail closed.
ircserver.cloakKey      | Optional cloaking passphrase treated as a secret (trimmed and SHA-256 hashed). Unset or empty selects a random key for the tunnel lifetime, so set it for a stable cloak across restarts. Never logged.
ircserver.fakeHostname  | Cloaked hostname template; `%f` is the destination b32 hash and `%c` is the keyed cloak (default `%f.b32.i2p`).
ircserver.webircSpoofIP | IP address sent in the WEBIRC command (default `127.0.0.1`). Invalid addresses fail closed.
ircserver.webircPassword| Password for `ircserver.method=webirc`, treated as a secret and never logged. Required for WEBIRC.
webircpassword          | Legacy WEBIRC password. A nonempty value selects `webirc` when `ircserver.method` is not set; explicit `ircserver.method` and `ircserver.webircPassword` take precedence.

UDP Tunnels
-----------

Point-to-point UDP uses `udpclient` and `udpserver`. Streamr distributes
one local UDP stream to multiple subscribers.

### Point-to-point UDP

On the server router, forward I2P port 1194 to a UDP service listening on
`127.0.0.1:1194`. Configure the service to reply from this same address
and port. The tunnel drops replies from other endpoints.

```ini
[vpn-server]
type = udpserver
keys = vpn-server.dat
inport = 1194
host = 127.0.0.1
port = 1194
address = 127.0.0.1
enableuniquelocal = false
```

On the client router, replace `vpn.example.i2p` with the server's
I2P address or a name in your address book. Point the
local application at `127.0.0.1:11940`. Its source port becomes the
return port over I2P.

For a blinded b33 address, provision any required secret and client
authorization first. The client waits for an authenticated encrypted
LeaseSet before it forwards traffic. During startup or a failed lookup,
local packets can be lost. Retry from the application after the router
connects. The tunnel keeps its blinded lookup mode if the route expires.

```ini
[vpn-client]
type = udpclient
keys = vpn-client.dat
address = 127.0.0.1
port = 11940
destination = vpn.example.i2p
destinationport = 1194
datagramversion = 3
gzip = false
```

Parameter | `udpclient` | `udpserver`
----------|-------------|------------
`address` | Numeric listener address. Defaults to `127.0.0.1`. | Numeric source address for local forwarding. Defaults to loopback in the service's address family.
`port` | Required local UDP listener port. | Required local UDP service port.
`destination`, `host` | Set `destination` to the remote I2P destination. | Set `host` to the numeric IP address of the local service.
`destinationport`, `inport` | Set `destinationport` to the server's I2P port. The default sends to port 0. | `inport` defaults to `port`. Explicit 0 registers a fallback for otherwise unclaimed ports.
`keys` | Defaults to `transient`. Use a separate file for a stable identity. | Required. Keep the file to preserve the published address.
`gzip` | Defaults to `true`. | Defaults to `false`.
`maxwindow` | Version 3 send window limit. Defaults to 1,000 and is clamped to 500–8,192. | Same range and default for replies.

Use separate identities for independent UDP clients. Each client needs
the default receiver on its destination. An overlapping registration can
prevent startup. Tunnels sharing a destination use the compression setting
of its first datagram service. The server's `enableuniquelocal` maps each
peer to a loopback source address when forwarding from IPv4 loopback.
It defaults to `true` except for `host = ::1`. Disable it if your system
or service rejects other loopback addresses.

The client selects `datagramversion` 1, 2 or 3 (I2CP protocols 17, 19 or
20). The server uses the peer's version for repliable replies. The default,
version 3, requires a ratchet session and matching sender LeaseSet at the
receiving tunnel. Its acknowledgments control the send window. They do
not guarantee application delivery or retransmit lost payloads.

Each tunnel tracks up to 1,024 conversations. Two local clients using the
same source port on different addresses cannot share a live return route.
Idle routes normally expire after 120 seconds. Set `keepaliveinterval`
on the client to send an empty repliable datagram after that many idle
seconds. It uses the source port of the last local packet accepted for
forwarding. The default of 0 disables keepalives. The client retains that
route through longer intervals, but the server may expire its socket and
use a new source port.

**Authenticate application traffic.** Bursts can include raw protocol 18
datagrams with no sender field. When the incoming session identifies a
peer, the identity and both ports must match. Without that binding, a
packet can still reach a unique live route matching both ports. It cannot
create or refresh a route. Streaming filters, `accesslist` and `whitelist`
do not protect UDP.

These examples pair two OpenI2Pd routers. The Java I2PTunnel UDP server
base accepts protocol 17 and sends raw replies. For that receiver, use
`datagramversion = 1`. The client signs every request, including bursts.
Budget for the signing work and leave room for the sender destination and
signature within the 61 KiB limit per encoded datagram. Version 1 requires
online signing keys. In the reverse direction, the Java UDP client base
sends protocol 17 and accepts both protocol 17 and raw replies. Check
the application protocol and both port mappings with each peer.
SSU2 connectivity alone does not establish application compatibility.

### Streamr

For `type = streamrserver`, bind the producer application to `sourceport`
and send its packets to `port` on the same loopback `address` (default
`127.0.0.1`). These two UDP ports must be different and nonzero. Use
a dedicated `keys` file for a stable producer identity. The default is
transient. Any I2P identity can subscribe using signed protocol 17
datagrams. This mode is suitable for public content only.

For `type = streamrclient`, specify the producer's unblinded I2P
`destination` and the player's loopback `address` and UDP `port`. The client
requires transient keys. Both profiles use dedicated public destinations.
Match the producer's `inport` to the client's `destinationport` (default 0).
Java Streamr swaps the subscription ports for payload delivery. Its raw
protocol 18 payloads have **no sender authentication**. Use only a player
prepared to process arbitrary, untrusted UDP input.

Subscribers send an initial request, retry every two seconds five times,
then renew every 10 seconds. Each producer keeps at most ten
destination and port pairs and expires each after 60 seconds of silence.
Both sides drop oversized packets (over 16 KiB) and cap delivery at
1 MiB and 1,024 copies per second, including fanout. Stopping a client
attempts to unsubscribe. Unsubscription, expiry or producer shutdown
revokes pending deliveries. Packets already handed to I2P can still arrive.

HTTP proxy
-----------

The HTTP proxy interface can be defined in ``tunnels.conf``.

Here's an example of a HTTP proxy:

```ini
[http-proxy]
type = httpproxy
address = 127.0.0.1
port = 4444
keys = http-proxy-keys.dat
```

If the built-in `[httpproxy]` listener is enabled (default port `4444`), choose a
different port for the tunnel proxy or disable the built-in listener to avoid a
bind conflict.

Parameter           | Description
--------------------|--------------------
address             | Local address HTTP proxy binds to (default: `127.0.0.1`)
port                | TCP port HTTP proxy binds to.
outproxy            | It will be used when requesting addresses outside the I2P network (e.g, http://outproxy.acetone.i2p:3128)
senduseragent       | Pass real User-Agent (default: false)
auth.enabled        | Require local HTTP Basic authentication on this proxy (default: false)
auth.username       | Accepted username, 1..255 bytes; empty fails closed
auth.password       | Accepted password, 1..255 bytes; never logged or forwarded
addresshelper       | Enable address helper (default: true)

The reserved local host `proxy.i2p` is answered before any address-book,
resolver or outproxy lookup. `/` returns 200 `I2P HTTP proxy OK` with a
one-day cache lifetime and ignores query strings; `/add` returns 409; `/b32`
without a query returns 409 and with a query returns 400; other paths return
404. These fixed replies never add address-book entries or update b32 or
blinding state. CONNECT requests for `proxy.i2p` are refused with 403. Missing
outproxy configuration answers 503 Service Unavailable.

Clearnet requests require a dotted name or IPv6 literal after removing all
trailing dots; single-label names such as `intranet` or `intranet.` are
refused before any resolver. A failed I2P address-book lookup answers 502 for
ordinary names and short b32 hosts, 504 for a 52-character b32 label at the
lookup threshold (including an invalid Base32 alphabet), and 400 for
malformed 61–63-character `.b32.i2p` labels or other wrong-length b32 labels.
Response filtering for the proxy and HTTP tunnels removes `Set-Cookie`
headers whose `Domain` is exactly `i2p`, `b32.i2p`, `i2p.alt` or
`b32.i2p.alt` (optionally dotted, quoted or case-varied), while normal cookies
such as `Domain=example.i2p` are preserved.

Socks proxy
-----------

The SOCKS proxy interface can be defined in ``tunnels.conf``.

Here's an example of a Socks proxy:

```ini
[alt-socks]
type = socks
address = 127.0.0.1
port = 14447
keys = socks-keys.dat
```

Parameter           | Description
--------------------|--------------------
address             | Local address Socks proxy binds to (default: `127.0.0.1`)
port                | TCP port Socks proxy binds to
outproxy            | It will be used when requesting addresses outside the I2P network. e.g, outproxy = PROXY_ADDRESS
destinationport     | It set the upstream proxy port  (default: 0, used when `outproxy` is set). e.g, destinationport = PROXY_PORT
auth.enabled        | Require local RFC 1929 username/password authentication (default: false)
auth.username       | Accepted username, 1..255 bytes; empty fails closed
auth.password       | Accepted password, 1..255 bytes; never logged or forwarded

Torrents tunnels
----------------

A `torrents` tunnel is a dedicated I2P tunnel for the built-in BitTorrent
engine. It carries the common tunnel settings (keys, signature type, I2CP
parameters) and a bounded torrents directory, tracker list, optional I2P DHT
and optional loopback-only JSON-RPC endpoint. The browser console has been
removed; use the native `i2pd-tui` Torrents view. See
[OpenI2Pd Built-in Torrent Client](../tutorials/Filesharing/built-in-torrent/built-inTorrent.md)
and the optional [Torrents JSON-RPC API](../tutorials/Filesharing/built-in-torrent/torrents-rpc.md).

```ini
[torrents]
type = torrents
torrentsdir = /path/to/torrents
keys = torrents.dat
trackers = http://tracker.example.i2p/announce
signaturetype = 7
dht = true
dhtfile = dht.dat
```

Parameter           | Description
--------------------|--------------------
torrentsdir         | Directory where `.torrent`, `.part`, `.resume` and downloaded files are stored. **Mandatory**; the directory must already exist and is containment-checked.
enable, startOnLoad | Both must permit startup. A disabled torrent service has a status row, with no transfer engine, key creation, DHT writer or RPC listener. Restart the router to activate it.
isolatedstorage     | Require the [payload storage worker](../torrent/storage-worker.md). Available on Linux and OpenBSD. Startup fails for the service when the requested worker is unavailable. Defaults to `false`.
keys                | Destination key file. Same file in several tunnels shares the same local destination; empty/`transient` creates transient keys. (default: `transient`)
trackers            | Comma-separated I2P tracker announce URLs shared by all torrents in this tunnel. Clearnet trackers are rejected. (default: empty)
trackerpolicy       | `flat` (default) announces every eligible tracker like Java 2.14.1; opt-in `ordered` implements BEP 12 tier shuffle, active-tier suppression and monotonic failover, reset on edit/remove/stop/restart. Private torrents always use only their primary tracker.
opentrackers        | `false` (default) preserves explicit-tracker audiences; `true` lets configured/common I2P trackers join public torrents with metadata-validated explicit trackers (never private torrents or unresolved magnets). In ordered mode they form the final fallback tier.
signaturetype       | Signature type for new keys. (default: 7)
dht                 | Enable the I2P-only DHT for peer discovery. (default: true)
dhtfile             | DHT routing-table file. If empty and the keys are transient, the DHT is non-persistent. (default: empty)
downloadkib         | Session/tunnel download admission budget in KiB/s; `0` unlimited; runtime-editable through the session command. (default: 0)
uploadkib           | Session/tunnel upload admission budget in KiB/s; `0` unlimited; runtime-editable through the session command. (default: 0)
uploadslots         | Maximum interested uploaders across the tunnel, 1..200. (default: 20)
maxfilespertorrent  | Maximum files admitted per torrent, 1..10000. (default: 2000, matching Java I2PSnark)
torrentdownloadkib  | Config-only per-torrent download layer beneath the session budget in KiB/s; `0` unlimited. (default: 0)
torrentuploadkib    | Config-only per-torrent upload layer beneath the session budget in KiB/s; `0` unlimited. (default: 0)
peerdownloadkib     | Config-only per-peer download layer beneath the torrent budget in KiB/s; `0` unlimited; web seeds skip this layer. (default: 0)
peeruploadkib       | Config-only per-peer upload layer beneath the torrent budget in KiB/s; `0` unlimited. (default: 0)
rpcport             | Optional Transmission-compatible JSON-RPC port. `0` disables the server. (default: 0)
rpcpath             | URL path prefix for the RPC endpoint (`/<rpcpath>/rpc`; `/rpc` when empty). (default: empty)
rpcaddress          | Loopback bind address for the RPC server. Non-loopback addresses are refused. (default: `127.0.0.1`)
rpcauth             | Enable HTTP Basic Authentication for the RPC. `rpcuser`/`rpcpass` must be non-empty and bounded; the listener remains loopback-only. (default: false)
rpcuser             | RPC Basic Auth username. (default: empty)
rpcpass             | RPC Basic Auth password. (default: empty)

To share an RPC port, use the same loopback address and a distinct
`rpcpath` for each active tunnel. When the port or path conflicts with
an existing listener, the new endpoint is unavailable. Check the tunnel
in the terminal before restarting a transfer. The engine can run without
the optional RPC listener.

If startup fails after a persistent destination has been created,
the key file stays in place. Correct the directory or storage settings
and retry with that file to keep the same identity. A failed transfer
engine does not promote an existing private destination to public use.

After a successful public HTTP/UDP tracker response, the router may add at
most 36 new I2P peer hashes from that response to its local I2P DHT record.
It filters itself, duplicates, private torrents and stopped or removed
swarms, keeps the existing 128-peer DHT cap and TTL/purge behavior, and never
falls back to public DHT or DNS discovery.

The former `web` tunnel option and `contrib/torrents/web` assets are not read
or shipped. The RPC is not a browser console: only POST + `application/json`
is accepted, CORS/preflight and static web paths are absent, and non-loopback
binding is refused.

I2CP parameters
---------------

These I2CP parameter are common for all tunnel types and specify settings for a local destination.

Parameter                     | Description
------------------------------|--------------------
inbound.length                | Number of hops of an inbound tunnel. 3 by default, 8 by max;  lower value is faster but have more deanonimize risks
outbound.length               | Number of hops of an outbound tunnel. 3 by default, 8 by max; lower value is faster but have more deanonimize risks
inbound.quantity              | Number of inbound tunnels, clamped to 1..16 (5 by default). Construction clamps out-of-range values; `Reconfigure()` rejects non-positive counts without changing the existing pool and clamps larger values.
outbound.quantity             | Number of outbound tunnels, clamped to 1..16 (5 by default) with the same construction/reconfigure rules.
inbound.lengthVariance        | Random number of hops to add or subtract to an inbound tunnel between -3 and 3. 0 by default **(since 2.42.0)**
outbound.lengthVariance       | Random number of hops to add or subtract to an outbound tunnel between -3 and 3. 0 by default **(since 2.42.0)**
inbound.nickname              | Custom nickname for inbound tunnels to show in administrative views
outbound.nickname             | Custom nickname for outbound tunnels to show in administrative views
inbound.randomKey             | Base64 encoded 16 or 32 bytes key used for inbound tunnels peer ordering
outbound.randomKey            | Base64 encoded 16 or 32 bytes key used for outbound tunnels peer ordering 
crypto.tagsToSend             | Number of ElGamal/AES tags to send. 40 by default; too low value may cause problems with tunnel building
crypto.ratchet.inboundTags    | Inbound ratchet tag window. Zero or an omitted value uses 320. The maximum is 320. Opening a datagram listener leaves the configured value unchanged.
explicitPeers                 | Comma-separated canonical I2P Base64 router hashes, nearest peer first. A nonempty list caps each direction at one tunnel and limits length to the available peers.
trustedRouters                | Comma-separated canonical I2P Base64 hashes allowed next to this router. The first explicit peer must also be allowed. Invalid lists prevent pool activation. Recreate the destination to change either list.
i2p.streaming.maxMessageSize | Payload ceiling in bytes on a native Streaming destination. Optional decimal 0..1812; values 0..511 are clamped to 512 and values above 1812 are rejected. The effective limit also respects the peer, route (1730 or 1812) and space left after SYN options and signatures in a 3072-byte frame. A SYN without a MAX_PACKET_SIZE option defaults the peer limit to 1730 rather than retaining the ratchet maximum. Set on creation. A live shared destination must already match.
i2p.streaming.initialAckDelay | Initial ACK delay in milliseconds. Defaults to 200 for omitted or negative values. Values above 9,000 use the initial retransmission deadline of 9,000 ms.
i2p.streaming.answerPings     | Enable sending pongs. 1 or true, 0 or false (default: 1)
i2p.streaming.maxOutboundSpeed| Max outbound speed of stream in bytes/sec. (default: 1730000000)
i2p.streaming.maxInboundSpeed | Max inbound speed of stream in bytes/sec. (default: 1730000000)
i2p.streaming.profile         | Bandwidth usage profile. 1 - bulk(high), 2- interactive(low). (default: 1)
i2p.streaming.maxConcurrentStreams  | Total limit for streams at the time. (default: 2048)
i2p.streaming.maxConnsPerMinute  | Max number of incoming connections per minute per ratchet key (default: 0 - unlimited)
i2p.streaming.maxConnsPerHour    | Max number of incoming connections per hour per ratchet key (default: 0 - unlimited)
i2p.streaming.maxConnsPerDay     | Max number of incoming connections per day per ratchet key (default: 0 - unlimited)
i2p.streaming.maxTotalConnsPerMinute | Max number of incoming connections per minute across all ratchet keys (default: 0 - unlimited)
i2p.streaming.maxTotalConnsPerHour   | Max number of incoming connections per hour across all ratchet keys (default: 0 - unlimited)
i2p.streaming.maxTotalConnsPerDay    | Max number of incoming connections per day across all ratchet keys (default: 0 - unlimited)
i2p.streaming.maxWindowSize   | Maximum window in packets, bounded to 3–512. Defaults to 512. The peer can further limit the effective window.
i2p.streaming.maxResends      | Maximum number of retransmissions before failure. Defaults to 10. Zero disables retries. Negative values select zero.
i2p.streaming.dontSign        | Legacy suppression of selected signatures. CLOSE is always signed. Keep the default (false) for interoperability.
i2p.streaming.limitAction     | Streaming refusal action: `reset` (default), `drop`, `http` (429), `http503` or one bounded custom HTTP/1.x response. Access/blacklist denials stay silent; filter denials use this action with `Retry-After: 0`.
i2cp.enableAccessList         | Enable this destination's streaming access list (true/false or 1/0; default false)
i2cp.enableBlackList          | Enable this destination's streaming blacklist (true/false or 1/0; default false)
i2cp.accessList               | Bounded comma/semicolon/whitespace-separated peer list (hashes, destinations, `.b32.i2p` or locally resolvable `.i2p` names; 64 KiB, 4096 entries, 1024 bytes per token)
i2cp.messageReliability       | `none` suppresses all outbound I2CP MessageStatus frames while payload delivery continues.
i2cp.leaseSetType             | Type of LeaseSet to be sent. 1, 3 or 5. (default: 3)
i2cp.leaseSetOption.0         | Optional published service record as key=value. Number consecutively from .0 through .9, at most 255 bytes per pair and 2048 encoded bytes total. Only standard or encrypted LS2 destinations may carry these records. Never include secrets. Services sharing a destination must agree.
i2cp.leaseSetEncType          | Comma separated encryption types to be used in LeaseSet type 3 or 5. Default is `6,4` when post-quantum support is compiled in and the provider supports it; otherwise `4` for server destinations or `4,0` for clients. Leave defaults unless a peer requires a specific type.
i2cp.leaseSetPrivKey          | Decryption key for encrypted LeaseSet in base64. PSK or private DH
i2cp.leaseSetSecret           | Optional encrypted LeaseSet blinding secret as base64 of 1..255 printable UTF-8 bytes (no C0/DEL/C1 controls). Produces a secret-blinded b33 address (FLAG_SECRET); clients must supply the same secret via I2CP BlindingInfo. Never logged; no automatic rotation; changing it requires restarting/republishing the destination. Prefer the tunnel configuration file or a private secret file.
i2cp.leaseSetAuthType         | Authentication type for encrypted LeaseSet. 0 - no authentication(default), 1 - DH, 2 - PSK
i2cp.leaseSetClient.dh.nnn    | Client name:client's public DH in base64, for authentication type 1, nnn is integer
i2cp.leaseSetClient.psk.nnn   | Client name:client's PSK in base64, for authentication type 2, nnn is integer
latency.min                   | Minimum tunnel latency in milliseconds (0 = no minimum) (default:0)
latency.max                   | Maximum tunnel latency in milliseconds (0 = no maximum) (default:0)
i2cp.dontPublishLeaseSet      | Don't publish the LeaseSet when true. Defaults to false for server tunnels that publish a destination and true for destinations that stay local.
i2cp.closeIdleTime            | Idle timeout in milliseconds after which the client tunnel session stops building tunnels (default: 0 = disabled)
i2cp.newDestOnResume          | Generate a new destination (keys) when resuming from idle (default: false). This option is ignored unless closeIdleTime > 0.

Other examples
--------------

```ini
# outgoing tunnel sample, to remote service
# mandatory parameters:
# * type -- always "client"
# * port -- local port to listen to
# * destination -- I2P hostname
# optional parameters (may be omitted)
# * keys -- our identity, if unset, will be generated on every startup,
#     if set and file missing, keys will be generated and placed to this file
# * address -- local interface to bind (default: 127.0.0.1)
# * signaturetype -- signature type for new destination; 7 (EdDSA/SHA512) is the default
[IRC]
type = client
address = 127.0.0.1
port = 6668
destination = irc.ilita.i2p
keys = irc-keys.dat
#
# incoming tunnel sample, for local service
# mandatory parameters:
# * type -- "server" or "http"
# * host -- IP address of our service
# * port -- port of our service
# * keys -- file with LeaseSet of address in i2p
# optional parameters (may be omitted)
# * inport -- optional, I2P service port, if unset - the same as 'port'
# * accesslist -- comma-separated list of I2P addresses, allowed to connect
#    every address is b32 without '.b32.i2p' part
[LOCALSITE]
type = http
host = 127.0.0.1
port = 80
keys = site-keys.dat
#
[IRC-SERVER]
type = server
host = 127.0.0.1
port = 6667
keys = irc.dat
```

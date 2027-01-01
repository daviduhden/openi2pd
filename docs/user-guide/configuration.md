<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

OpenI2Pd configuration
======================

Use `i2pd.conf` for the router and its built-in listeners. Define individual
client and server tunnels in [tunnels.conf](tunnels.md). Start with an
owner-protected copy of your working configuration. Keep a second copy for
rollback and follow the [service guide](../administration/README.md) to
restart the same instance and check its logs.

## Reading and changing settings

Use one `key = value` per line. A section adds its name and a dot to every
following key until the next section. Put global options first. Use `#` for
comments. For example, the following file sends foreground logs to standard
output and binds the HTTP proxy to the local computer.

```ini
log = stdout
loglevel = warn

[httpproxy]
enabled = true
address = 127.0.0.1
port = 4444
```

The last setting corresponds to `--httpproxy.port=4444`. Explicit command-line
options take precedence. Check the service definition before editing a file.
The daemon rejects unknown keys and command-line proxy credentials. Never
place secrets in shell history or service arguments. See the [sample
configuration](https://github.com/daviduhden/openi2pd/blob/main/contrib/i2pd.conf) for additional examples.

Unless a section describes a live action, restart after editing the main
file. A tunnel reload does not reread it. A live change in the TUI can be
temporary. To keep it, update the corresponding startup setting too.

### Security checklist

Review these choices before exposing a router to other users or networks:

- Keep HTTP, SOCKS, SAM, BOB, I2CP, I2PControl and the TUI endpoint on
  loopback unless a separate access policy protects them. Changing a bind
  address can expose an administrative or proxy service.
- Set `httpproxy.auth.enabled` or `socksproxy.auth.enabled` when other local
  users can reach the listener. Keep credentials in the protected
  configuration file, not on the command line.
- Keep `httpproxy.addresshelper` disabled on a shared HTTP proxy unless you
  accept that a jump URL can add an address-book mapping. An outproxy sees
  traffic leaving I2P and adds another party to the route.
- Keep `reseed.verify = true`; disabling SU3 verification prevents startup.
  Keep reseed and family certificates owned by the service and not writable
  by other users.
- Use `sam.auth`/`sam.tls` or `i2cp.auth`/`i2cp.tls` for non-loopback
  application listeners, and install only the generated verifier files.
- Change the default `i2pcontrol.password` before enabling I2PControl.
  Prefer the derived `i2pcontrol.passwd` artifact and a private listener.
- Protect the data directory, key files, torrent roots and backups. Enable
  privilege-separation roles only after provisioning their accounts and
  paths; a missing worker fails closed.
- On OpenBSD keep pledge and unveil enabled. On Linux, service-manager
  hardening is additional defence and does not isolate the router core.

## Available options

Use `i2pd --help` to see the keys registered by the installed build. The
tables use dotted names, `true` and `false` for booleans, decimal integers
for counts and ports, and literal strings for paths, names and addresses.
A port fits in 16 bits. Use 1–65535 for an explicit listener and reserve
zero for options that define automatic selection. Settings for optional
features take effect only when their parent feature is enabled. Some
builds omit platform-specific keys.

For example, write `enabled = false` under `[sam]` to disable the SAM
listener. Use `port = 4448` under `[socksproxy]` to move SOCKS to an
unused port, restart, and update the application to use that port.
Restore the old values and restart to undo the change. Never point a
client at an occupied port without checking which program owns it.

### General options

Option                                 | Description
-------------------------------------- | --------------------------------------
conf | Path selected with `--conf`. Without it the daemon tries `<datadir>/i2pd.conf` and allows a missing default file. An explicit missing or unreadable file stops startup.
tunconf | Tunnel file path. Defaults to `<datadir>/tunnels.conf`.
tunnelsdir | Directory for additional `.conf` files. Defaults to `<datadir>/tunnels.d`. The packaged systemd unit passes `/etc/i2pd/tunnels.conf.d`.
certsdir                               | Path to certificates used for verifying .su3, families (default under `<datadir>/certificates`). Reseed signer certificates live under `certificates/reseed`; revocation lists live under `certificates/revocations` (legacy CRLs under `certificates/reseed` are still accepted).
pidfile                                | Where to write pidfile (default: `<datadir>/i2pd.pid`, not used in Windows; packaged services pass `/run/i2pd/i2pd.pid`)
log | Destination for logs. Unix foreground mode defaults to `stdout`. Daemon mode redirects an empty value or `stdout` to `file`. Unix also supports `syslog`. The Windows GUI uses `file`.
logfile | File path used with `log = file`. An empty path selects `<datadir>/i2pd.log`. For a packaged service, check the account's write access and the service arguments first.
loglevel | Minimum severity to record. Choose `debug`, `info`, `warn` (default), `error`, `critical` or `none`.
lang                                   | Native UI/daemon language: en, es, ru, zh-Hans; empty follows the process locale (see [language policy](../i18n.md))
logclftime                             | Write full CLF-formatted date and time to log (default: false (write only time))
datadir | Path to private router state, including identity keys. Set it on the command line before configuration lookup.
host                                   | Router external IP for incoming connections (default: auto if SSU2 is enabled)
port                                   | Port to listen for incoming connections (default: auto (random))
daemon                                 | Router will go to background after start (default: false; service managers should leave it false so they can supervise the foreground process)
foreground | Stay in the foreground even if `daemon=true`. Service managers can pass `--foreground` to supervise the process directly. Default false.
service                                | Router will use system folders like '/var/lib/i2pd' (on Unix) or 'C:\ProgramData\i2pd' (on Windows). Ignored on Android; macOS is not a supported platform (default: false)
ifname                                 | Network interface to bind to
ifname4                                | Network interface to bind to for IPv4
ifname6                                | Network interface to bind to for IPv6
address4                               | Local address to bind to for IPv4
address6                               | Local address to bind to for clearnet IPv6
reservedrange                          | Check remote RI for being in blacklist of reserved IP ranges (default: enabled)
tunneldiversity                        | Reject repeated families and shared subnets throughout tunnel paths (default enabled). Only isolated labs with both this and reservedrange disabled can relax these checks. Duplicate identities remain forbidden.
trafficarchive                         | Keep aggregate bandwidth charts in a private local file (default false). Six-hour averages expire after four days, daily averages after 16 days. Set false and restart to purge. See [local charts](../tui-ipc.md#long-term-traffic-charts).
nat                                    | If true, assume we are behind NAT (default: true)
ipv4                                   | Enable communication through IPv4 (default: true)
ipv6                                   | Enable communication through clearnet IPv6 (default: false)
notransit                              | Router will not accept transit tunnels, disabling transit traffic completely. G router cap will be published (default: false)
floodfill                              | Enable the floodfill role manually (default: false). Takes precedence over floodfillauto.
floodfillauto                          | Allow automatic public floodfill participation (default: false). Requires two hours of uptime, published IPv4 on NTCP2 and SSU2, transit enabled with at least 128 KiB/s shared, 12 connected peers and low congestion. Promotion requires fewer than 100 known floodfills, recent transit growth (15 minutes) and clock agreement within ten seconds. Clock evidence expires after 96 hours for consensus or 15 minutes for three distinct authenticated outbound SSU2 observations. A healthy router waits six hours between role changes and leaves above 200 known floodfills. Loss of eligibility can stop participation earlier. Hidden routers cannot join automatically.
netdb.correctfloodfill                 | Opt in to sending a local non-floodfill RouterInfo to the original authenticated session after a direct RI lookup miss or accepted direct RI publication with an acknowledgement (default: false). One correction per peer per ten minutes, at most 64 total in that interval. Disabled in hidden mode.
netdb.adaptiveadmission                | Opt in to probabilistic admission for unsolicited RouterInfo publications older than ten minutes above 75% occupancy (default: false), including tokenless direct and tunnel-origin stores. Keeps the hard cap. Matched lookup replies, updates and reseed bypass the probability check.
bandwidth | Integer KB/s or value with suffix `b`, `kb`, `mb` or `gb`. Each unit uses a factor of 1000, so `100mb` means 100000 KB/s. Byte rates round down to whole KB/s. Invalid nonempty settings, including rates outside 1–2147483647 KB/s after conversion, select class L. See the class table below.
share                                  | Max % of bandwidth limit for transit. 0-100 (default: 100)
transport.inboundkib                   | Received NTCP2 frames and SSU2 datagrams admitted per second in KiB. Zero disables pacing (default), capped at 1048576.
transport.outboundkib                  | Outgoing transport budget in KiB/s. Same range and default as inbound.
transport.burstkib                     | Initial and maximum credit per enabled direction, clamped to 128–65536 KiB (default 256).
privsep.enabled                        | Enable optional isolated worker processes for logging and delegated roles (default: false). See [process capabilities](../security/process-capabilities.md).
privsep.log | Boolean, default true when workers are enabled. Unix requires a file or syslog sink. Windows requires a dedicated file. A forced stdout sink prevents isolated logging. Set the destination with the global `log` option before the first section.
privsep.artifacts | Boolean, default false. Delegate supported files, including `i2pcontrol.passwd` and Sybil reports, to the data-storage worker. Prepare the separate I2PControl TLS key and certificate before startup. A missing worker operation cannot fall back to direct access. See the [IPC file inventory](../security/ipc-protocol.md).
privsep.routerstorage                  | Delegate `router.keys`, `router.info`, `ntcp2.keys` and `ssu2.keys` to the router-storage worker (default: false); requires the configured worker identity and storage policy.
privsep.torrentroots | OpenBSD only. Comma-separated worker reservations relative to the data directory's `torrents` folder. Empty by default. Provision each root first. Missing or foreign roots are refused.
privsep.user                           | Unprivileged worker account; root cores with worker isolation require a non-root identity. The core itself is not dropped or chrooted by this option.
privsep.group                          | Worker group; requires `privsep.user` and defaults to that account's primary group.
privsep.reseedverifier                 | Require the [signed reseed verifier](../security/ipc-protocol.md#signed-reseed-verifier) on Linux, OpenBSD, Windows or Android. A worker rechecks SU3 and extracts records. Windows requires LPAC. Android binds a dedicated isolated service per exchange and discards incomplete batches. Unsigned ZIP import and local fallback are disabled. Off by default.
privsep.logrotate | Enable a second 64 MiB log file with the suffix `.next` (default false). Requires POSIX, `privsep.enabled=true`, `privsep.log=true` and file logging. A nonempty secondary file remains active after restart. Both files are append-only. Stop the router and archive both before reuse.
privsep.routersigner                   | Linux only. Enable the [RouterInfo signer](../security/ipc-protocol.md#routerinfo-signer) for pre-provisioned Ed25519/X25519 routers on the default network without a family. Requires `privsep.routerstorage=true` and the v7 router-file read capability; enabled SSU2 requires a separately authorized control signer. No local signing fallback. Disabled by default.
privsep.network                        | Opt in to the [direct SSU2 worker](../security/ipc-protocol.md#direct-udp-worker) on Linux with Landlock and seccomp. Requires SSU2 without a proxy and an unprivileged worker identity. Failure stops the router without falling back to core UDP sockets. NTCP2 delegation is independent. Disabled by default.
privsep.ntcp2                          | Opt in to the [direct TCP worker](../security/ipc-protocol.md#direct-tcp-worker) on Linux with Landlock, seccomp and an unprivileged worker identity. Requires direct NTCP2 without proxy, mesh, interface or local address overrides. Up to 1024 connecting and active streams per worker. Startup and worker failure stop the router without direct TCP fallback. Disabled by default.
family                                 | Name of the local router family. Use 1–32 lowercase ASCII letters, digits, dot, underscore or hyphen, including at least one letter or digit. No leading, trailing or repeated dots. Requires a unique current self-signed P-256 certificate under `certificates/family` with subject and issuer CN `<name>.family.i2p.net`, plus `family/<name>.key` in the data directory. Protect the parent directories and restrict the key to its owner. Invalid enrollment prevents startup.
netid                                  | Network ID, router belongs to. Main I2P is 2.
stan                                   | For places with limited connectivity (default: false)

#### Notes

The optional transport budgets apply independently of `bandwidth` and
`share`. They count NTCP2 data-phase frames and SSU2 datagrams before
SOCKS encapsulation, including retransmissions. TCP handshakes, failure
drains and network headers are outside the budget. Limiting admission
cannot prevent incoming traffic from reaching the network interface.

Each direction reserves one eighth for each transport and one sixteenth
for control frames or small packets. Unused reservations can reduce the
effective rate. TCP bulk frames wait in arrival order, with up to 1024
waiters per direction and a ten-second deadline. Exceeding either limit
closes the affected session. Reliable SSU2 sends can wait up to two seconds
before sealing, with at most 1024 tickets and 64 queued slabs per session.
Control packets, retries and receive admission retain immediate limits. Very low
rates can cause retransmissions, connection failures and tunnel expiry.

| Bandwidth class | Router limit in KB/s |
|---|---|
| K | 12 |
| L | 48 |
| M | 64 |
| N | 128 |
| O | 256 |
| P | 2048 |
| X | 1000000 |

Without an explicit limit, a floodfill uses X. Other x86-64 builds use P
when the system reports four or more hardware threads and O otherwise.
Other architectures use L. Choose an explicit value on a metered connection.

Pass `--datadir` and `--service` when selecting the initial directory. On
OpenBSD the daemon resolves these settings again after parsing. The file
cannot select its own location.

### NTCP2

Option                                 | Description
-------------------------------------- | --------------------------------------
ntcp2.enabled                          | Enable NTCP2 (default: true)
ntcp2.published | Advertise the NTCP2 address in RouterInfo (default true).
ntcp2.port                             | Port to listen for incoming NTCP2 connections (default: auto - port from general section)
ntcp2.addressv6 | IPv6 address to publish for NTCP2. Leave unset for normal address selection. The registered default is `::`. An explicit setting follows the override path.
ntcp2.maxsessions                      | Limit on NTCP2 peer identities, including direct and proxied outbound attempts (default 1024, clamped to 1–8192 at startup). The last 5% of slots, rounded down, admit only new outbound identities. An authenticated inbound replacement reuses its identity's slot. Pending incoming handshakes have a separate limit of 512 source prefixes.
ntcp2.proxy | Leave empty for direct NTCP2. Use `http://host:port` for CONNECT or `socks://host:port` for SOCKS5. HTTP accepts Basic credentials. SOCKS5 requires a proxy that allows unauthenticated access. A proxy disables direct NTCP2 publication and cannot share its server with Yggdrasil or the direct TCP worker.
ntcp2.version                          | Protocol version. 2 - standard crypto, 3 - ML-KEM-512, 4 - ML-KEM-768, 5 - ML-KEM-1024 (default: 4 with post-quantum support and 2 without post-quantum support) 

Pending NTCP2 handshake admission uses IPv4 `/32` and ordinary IPv6 `/64`
keys, while Yggdrasil `0200::/7` peers use the full IPv6 `/128` so unrelated
mesh nodes do not share a pending slot.

### SSU2

Option                                 | Description
-------------------------------------- | --------------------------------------
ssu2.enabled                           | Enable SSU2 (default: true)
ssu2.bytewindow                        | Experimental byte-based congestion control (default false). Credits newly acknowledged first transmissions on the current path. Reduces once per loss flight and resets on migration. Compare latency, throughput and fairness before deployment.
ssu2.maxsessions                       | Limit pending and registered SSU2 sessions across both IP families (default 1024, range 1–8192). The last 5% rounded down are reserved for outbound sessions. Pending promotion uses one slot. Retained sessions count until destruction.
ssu2.published | Advertise the SSU2 address in RouterInfo (default true).
ssu2.port                              | Port to listen for incoming SSU2 connections (default: auto - 'port' from general section)
ssu2.proxy | Leave empty for direct SSU2. Use `socks://127.0.0.1:1080` or another numeric address with a SOCKS5 UDP relay that allows unauthenticated access. Bracket IPv6 addresses. A proxy disables direct SSU2 publication and cannot use the direct UDP worker.
ssu2.mtu4 | IPv4 maximum transmission unit in bytes. Unsigned 16-bit integer, default 0 for detection.
ssu2.mtu6 | IPv6 maximum transmission unit in bytes. Unsigned 16-bit integer, default 0 for detection.
ssu2.firewalled4                       | Set ipv4 network status to Firewalled even if OK (default: false)
ssu2.firewalled6                       | Set ipv6 network status to Firewalled even if OK (default: false)
ssu2.version                           | Protocol version. 2 - standard crypto, 3 - ML-KEM-512, 4 - ML-KEM-768 (default: 4 with post-quantum support, 2 without)
    

An invalid proxy for an enabled transport stops startup. Check proxy settings
before upgrading, especially SOCKS URLs with credentials and SSU2 hostnames.
Only traffic for the named transport goes through this proxy. Proxy mode also
affects router-wide peer testing and periodic RouterInfo publication. Review
the other transport, reseed, time synchronization and UPnP separately.
Put HTTP Basic credentials in the protected configuration file. Command-line
proxy options reject URLs with user information, even for disabled transports.

### Local TUI

The HTTP administrative console has been removed. `i2pd-tui` is a separate
client that connects to the router over a local IPC channel: a 0600 UNIX socket
on Unix or a local named pipe on Windows. Snapshots are read-only, but the
Config view can preview and apply four live runtime options
(`bandwidth`, `share`, `notransit`, `loglevel`) through one-time tickets;
other options are restart-required and no configuration file is written.
Torrent actions are explicit and confirmed; `t` toggles transit acceptance and
`L` cycles the daemon log level over the same authenticated local channel.
There is no generic configuration writer. The router runs without the TUI.

Option                                 | Description
-------------------------------------- | --------------------------------------
tui.enabled                            | Enable the local TUI IPC channel (default: true; false on Android)
tui.socket                             | Unix socket path or Windows logical endpoint (default: `<datadir>/i2pd-tui.sock`; the Windows pipe name is derived from it)

Relative `socket` values use the data directory. The explicit client
argument `--socket` can specify an absolute path or a path relative to
the current working directory. Restart both programs after changing the
configured endpoint.

Set `lang` before the first section for a shared language, or choose
`i2pd-tui --lang es` for one run (also `en`, `ru`, `zh-Hans`).
The standalone client can read `language` under `[tui]` in a separate
client file. Omit it from the shared file because the daemon rejects
`tui.language`.

On Unix the socket is created with mode 0600 and only accepts the daemon's
effective UID. On Windows the pipe uses a protected DACL and rejects remote
clients. See [TUI and IPC](../tui-ipc.md) and
[TUI on Windows](../TUI-WINDOWS.md). `i2pd-tui` provides status, peers,
tunnels, netDb/local destinations, reseed state, live logs and torrent
administration. It does not implement the removed web UI.

### HTTP proxy

The HTTP and SOCKS listeners use the same destination by default.
When both are active and their `keys` settings match, SOCKS reuses
the HTTP destination, including its tunnel settings. Use distinct
values such as `transient-http` and `transient-socks` to separate
their temporary identities. Any key name beginning with `transient`
selects temporary keys. Avoid that prefix for a persistent key file.
Use `shareddest` to select the [shared destination](#shared-local-destination).
Sharing an identity can link requests across applications.

For both proxies and the shared destination, `i2cp.leaseSetEncType` is an
ordered comma-separated list. The compiled default is `6,4` with
`OPENSSL_PQ` and `4,0` otherwise. Actual availability also depends on
the cryptographic provider. Leave these defaults in place unless a
client requires specific key types.

Option                                 | Description
-------------------------------------- | --------------------------------------
httpproxy.enabled                      | If HTTP proxy is enabled. (default: true)
httpproxy.address | Listen address, default `127.0.0.1`. Changing it can expose the proxy to other hosts.
httpproxy.port                         | The port to listen on (HTTP Proxy) (default: 4444)
httpproxy.keys | Destination selector or key file. Defaults to `transient-proxy`.
httpproxy.signaturetype                | Signature type for new keys if keys file is set. (default: 7)
httpproxy.inbound.length               | Inbound tunnels length if keys is set. (default: 3)
httpproxy.inbound.quantity             | Inbound tunnels quantity if keys is set. (default: 5)
httpproxy.inbound.lengthVariance       | Inbound tunnels length variance if keys is set. (default: 0)
httpproxy.outbound.length              | Outbound tunnels length if keys is set. (default: 3)
httpproxy.outbound.quantity            | Outbound tunnels quantity if keys is set. (default: 5)
httpproxy.outbound.lengthVariance      | Outbound tunnels length variance if keys is set. (default: 0)
httpproxy.outproxy | Upstream outproxy URL, empty by default. An exit can observe requests leaving I2P.
httpproxy.httpgzip | Negotiate bounded `x-i2p-gzip` compression for eligible direct HTTP resources. Defaults to false.
httpproxy.outproxyaffinity | Opt in to host and port affinity for ten minutes, with up to 128 bindings in memory. Failed exits cool down for 30 seconds. Default false.
httpproxy.httpoutproxy | Dedicated HTTP exit list. Omission inherits outproxy. An explicit empty list disables exits for HTTP.
httpproxy.connectoutproxy | Dedicated CONNECT exit list with the same inheritance. Neither group retries through the other.
httpproxy.auth.accounts | Load up to 64 HTTP accounts from private http.auth. Requires auth.enabled, realm openi2pd and no single-user settings. Incompatible with delegated artifacts. See [account administration](../tui-ipc.md#proxy-account-administration).
httpproxy.addresshelper                | Enable or disable addresshelper. (default: true)
httpproxy.senduseragent                | Legacy pass-through only for default profiles. Reveals browser identity if enabled. Default false.
httpproxy.useragent.i2p                | Internal HTTP profile. Use default (anonymous), anonymous, browser or omit.
httpproxy.useragent.exit               | External HTTP profile. Default selects the fixed browser profile. Both keys apply to all HTTP proxy listeners. CONNECT strips the outer field. TLS application headers remain under browser control.
httpproxy.auth.enabled | Require local authentication (HTTP 407) using the selected scheme. Defaults to false.
httpproxy.auth.username               | Accepted HTTP proxy username, 1..255 bytes. Never logged or forwarded.
httpproxy.auth.password               | Accepted HTTP proxy password, 1..255 bytes. Never logged or forwarded.
httpproxy.auth.type                   | Proxy authentication scheme: `basic` (default) or `digest` (RFC 7616 qop=auth, MD5/SHA-256)
httpproxy.auth.realm                  | Authentication realm sent to clients (default: openi2pd)
httpproxy.auth.failuredelay           | Milliseconds to delay a failed authentication attempt (default: 0)
httpproxy.i2cp.leaseSetType            | Type of LeaseSet to be sent. 1, 3 or 5. (default: 3)
httpproxy.i2cp.reduceIdleTime          | Idle milliseconds before targeting one tunnel per direction on an exclusive destination. Zero disables reduction. The minimum positive timeout is 30000.
httpproxy.i2cp.closeIdleTime           | Idle milliseconds before suspending tunnel builds. Zero disables suspension. The minimum positive timeout is 30000. Reduction is skipped if suspension comes first or at the same time.
httpproxy.i2cp.newDestOnResume         | Renew the destination only on activity after full suspension. Default false. Reduced demand and offline signing always retain the identity.
httpproxy.i2cp.leaseSetEncType         | Comma separated encryption types to be used in LeaseSet type 3 or 5
httpproxy.i2p.streaming.profile        | HTTP Proxy bandwidth usage profile. 1 - bulk(high), 2 - interactive(low). (default: 1)
httpproxy.i2p.streaming.maxWindowSize  | Maximum stream window in packets, bounded to 3–512. Defaults to 512.
httpproxy.latency.min                  | HTTP proxy min latency for tunnels (default: 0)
httpproxy.latency.max                  | HTTP proxy max latency for tunnels (default: 0)
httpproxy.i2cp.leaseSetPrivKey         | LeaseSet private key (Decryption key for encrypted LeaseSet) in base64. PSK or private DH
httpproxy.i2cp.leaseSetSecret          | Optional encrypted LeaseSet blinding secret as base64 of 1..255 printable UTF-8 bytes (no C0/DEL/C1 controls). Secret-blinded b33 addresses carry the secret flag, the value is never logged, there is no automatic rotation, and changing it changes the published address/store key. Read at startup; restart to change. Keep secrets in a protected file.
httpproxy.i2p.streaming.maxOutboundSpeed | Max outbound speed of HTTP proxy stream in bytes/sec (default: 1730000000)
httpproxy.i2p.streaming.maxInboundSpeed  | Max inbound speed of HTTP proxy stream in bytes/sec (default: 1730000000)
httpproxy.i2p.streaming.limitAction    | Streaming refusal action for this destination: `reset` (default), `drop`, `http` (429), `http503` or one bounded custom HTTP/1.x response
httpproxy.i2cp.enableAccessList        | Enable the per-destination streaming access list (true/false or 1/0; default false)
httpproxy.i2cp.enableBlackList         | Enable the per-destination streaming blacklist (true/false or 1/0; default false)
httpproxy.i2cp.accessList              | Bounded comma/semicolon/whitespace-separated peer list (hashes, destinations, `.b32.i2p` or locally resolvable `.i2p` names)

### Socks proxy

Option                                 | Description
-------------------------------------- | --------------------------------------
socksproxy.enabled                     | If SOCKS proxy is enabled. (default: true)
socksproxy.address | Listen address, default `127.0.0.1`. Keep it local unless access is restricted.
socksproxy.port                        | The port to listen on (SOCKS Proxy). (default: 4447)
socksproxy.keys | Destination selector or key file. Defaults to `transient-proxy`. See [proxy sharing](#http-proxy).
socksproxy.signaturetype               | Signature type for new keys if keys file is set. (default: 7)
socksproxy.inbound.length              | Inbound tunnels length if keys is set. (default: 3)
socksproxy.inbound.quantity            | Inbound tunnels quantity if keys is set. (default: 5)
socksproxy.inbound.lengthVariance      | Inbound tunnels length variance if keys is set. (default: 0)
socksproxy.outbound.length             | Outbound tunnels length if keys is set. (default: 3)
socksproxy.outbound.quantity           | Outbound tunnels quantity if keys is set. (default: 5)
socksproxy.outbound.lengthVariance     | Outbound tunnels length variance if keys is set. (default: 0)
socksproxy.outproxy.enabled | Allow forwarding through an outproxy. Defaults to false.
socksproxy.outproxy | Upstream address, default `127.0.0.1`. Use a trusted service for destinations outside I2P.
socksproxy.outproxyport | Upstream port, default 9050. Zero selects a local socket path in `socksproxy.outproxy` on supported platforms.
socksproxy.outproxytype | Select `auto` (default), `socks5` or `connect`. See [forwarding details](#policy-and-forwarding-details).
socksproxy.auth.enabled                | Require local RFC 1929 username/password authentication. Empty credentials fail closed. (default: false)
socksproxy.auth.username               | Accepted SOCKS username, 1..255 bytes. Never logged or forwarded.
socksproxy.auth.password               | Accepted SOCKS password, 1..255 bytes. Never logged or forwarded.
socksproxy.i2cp.leaseSetType           | Type of LeaseSet to be sent. 1, 3 or 5. (default: 3)
socksproxy.i2cp.reduceIdleTime         | Idle milliseconds before targeting one tunnel per direction. Disabled by default. As for HTTP, shared destinations stay active.
socksproxy.i2cp.closeIdleTime          | Idle milliseconds before suspension, with the same minimum and ordering as HTTP. Disabled by default.
socksproxy.i2cp.newDestOnResume        | Renew the destination after suspension unless it uses offline signing. Default false. The same three i2cp options also apply to individual TCP client tunnel sections without the proxy prefix.
socksproxy.i2cp.leaseSetEncType        | Comma separated encryption types to be used in LeaseSet type 3 or 5
socksproxy.i2p.streaming.profile       | SOCKS Proxy bandwidth usage profile. 1 - bulk(high), 2 - interactive(low). (default: 1)
socksproxy.i2p.streaming.maxWindowSize | Maximum stream window in packets, bounded to 3–512. Defaults to 512.
socksproxy.latency.min                 | SOCKS proxy min latency for tunnels (default: 0)
socksproxy.latency.max                 | SOCKS proxy max latency for tunnels (default: 0)
socksproxy.i2cp.leaseSetPrivKey        | LeaseSet private key (Decryption key for encrypted LeaseSet) in base64. PSK or private DH
socksproxy.i2cp.leaseSetSecret         | Optional encrypted LeaseSet blinding secret as base64 of 1..255 printable UTF-8 bytes (no C0/DEL/C1 controls). Secret-blinded b33 addresses carry the secret flag, the value is never logged, there is no automatic rotation, and changing it changes the published address/store key. Read at startup; restart to change. Keep secrets in a protected file.
socksproxy.i2p.streaming.maxOutboundSpeed | Max outbound speed of SOCKS proxy stream in bytes/sec (default: 1730000000)
socksproxy.i2p.streaming.maxInboundSpeed  | Max inbound speed of SOCKS proxy stream in bytes/sec (default: 1730000000)
socksproxy.i2p.streaming.limitAction  | Streaming refusal action for this destination: `reset` (default), `drop`, `http` (429), `http503` or one bounded custom HTTP/1.x response
socksproxy.i2cp.enableAccessList      | Enable the per-destination streaming access list (true/false or 1/0; default false)
socksproxy.i2cp.enableBlackList       | Enable the per-destination streaming blacklist (true/false or 1/0; default false)
socksproxy.i2cp.accessList            | Bounded comma/semicolon/whitespace-separated peer list (hashes, destinations, `.b32.i2p` or locally resolvable `.i2p` names)

### SAM interface

Option                                 | Description
-------------------------------------- | --------------------------------------
sam.enabled                            | If SAM is enabled. (default: true)
sam.address | TCP and UDP listen address. Defaults to `127.0.0.1`.
sam.port | TCP listen port. Defaults to 7656. Set `sam.enabled=false` to disable the bridge.
sam.portudp | UDP listen port. Zero (default) selects one below a nonzero TCP port, normally 7655.
sam.singlethread                       | If false every SAM session runs in own thread. (default: true)
sam.pinginterval                       | Opt-in PING and matching PONG timeout for idle SAM 3.2+ session control sockets in seconds (0 disables, otherwise 30–3600). Stream sockets are excluded.
sam.auth                               | Require a per-application token on TCP. Defaults to false.
sam.tls                                | Require TLS on the SAM listener. Defaults to false.

With `sam.auth=true`, each socket must send `USER` and `PASSWORD` in
`HELLO VERSION`. Use the account name and its 64 lowercase hexadecimal
token characters, without the file's final newline. The bridge refuses
UDP forwarding, UDP input and STREAM FORWARD. Use STREAM ACCEPT and
TCP-framed datagrams. Session IDs remain unique across the bridge.
The AUTH command cannot edit the policy. Authentication provides no
transport encryption.

#### Provision local application tokens

In an empty, owner-only directory outside the checkout, run the source
utility on POSIX. Replace the script path with its absolute path.

```sh
perl /path/to/openi2pd/tools/scripts/provision-client-auth.pl sam browser reader
```

The utility creates a fresh `sam-clients` directory. Deliver each
`NAME.token` privately to that application only. Install only `sam.auth`
as a regular file in the router data directory, owned by the daemon
account with mode 0600. Keep the directory private. Windows operators
can transfer the generated verifier file with a restrictive ACL.
Use a fresh private directory and replace the verifier file atomically
before restart to rotate or revoke access. A missing, malformed or
empty policy prevents authenticated startup. No application password
or token belongs in command arguments, configuration, logs or IPC.

Each LF-terminated record contains the service, account and lowercase
SHA-256 digest of `service:account:token`, separated by colons. Use
only independently generated random 256-bit tokens. Human passwords
are unsuitable. The listener accepts up to 64 accounts, with ASCII
letters, digits, underscore and hyphen in names of 1 to 32 characters.
After 16 failed verifications in a one-minute window the listener
refuses further attempts until that window ends. This shared limit
also affects legitimate applications.

SAM TCP SEND accepts at most 31,744 payload bytes for repliable
datagrams and 32,768 for RAW. The complete inflated I2P datagram must
fit in 32,768 bytes. Sender identity, signature, flags, options and
offline certificate reduce the available payload according to format.
Datagram3 uses a 32-byte hash and two flag bytes before options. Datagram2
and Datagram3 non-empty option mappings must be complete, duplicate-free
and strictly ordered by Java UTF-16 key comparison; a zero-length mapping
is valid and yields no options, while Datagram1 rejects non-empty options.
UDP input has a separate 32,768-byte limit including the SAM header.
These limits apply before compression and do not guarantee delivery.

#### Listener TLS

Keep SAM and I2CP bound to loopback by default. **Migration:** an
existing non-loopback listener (including a wildcard bind) must move
to loopback or enable both `auth` and `tls` in its service section
before upgrading. Use firewall rules to restrict access. TLS starts
immediately on TCP, requires TLS 1.2 or newer and never falls back to
plaintext. With either option enabled, SAM disables UDP and STREAM
FORWARD. Use STREAM ACCEPT and TCP-framed datagrams instead.

Install a dedicated PEM certificate chain (leaf first, up to 64 KiB)
and matching unencrypted PEM key (up to 16 KiB) in the private router
data directory. Use `sam.crt` and `sam.key` for SAM, `i2cp.crt` and
`i2cp.key` for I2CP. Use distinct keys unrelated to I2P identities.
Use regular files with no links, owned by the daemon with mode 0600
or an equivalent private Windows ACL. Restart to rotate credentials.
The daemon checks the leaf validity period at startup and when
accepting new connections. Clients must verify the server's trust
chain and configured host or IP. Use the independent application
tokens above for client authentication.

#### Forward hostnames

`STREAM FORWARD` and the `DATAGRAM`/`RAW` UDP-forward `PORT` endpoint
accept an IPv4 or IPv6 literal or a bounded ASCII hostname in `HOST`.
An omitted `HOST` keeps using the control connection's remote address.
IPv4/IPv6 literals stay synchronous. Hostnames are resolved
asynchronously with a 60-second bound before the reply or session
registration commits; a timeout, failure, client teardown or bridge stop
cancels and retires the resolver. Names ending in `.i2p` or `.i2p.alt`
and malformed hostnames are rejected without a system DNS lookup. UDP
forwarding and `STREAM FORWARD` remain disabled when `sam.auth` or
`sam.tls` is enabled.

### BOB interface

Option                                 | Description
-------------------------------------- | --------------------------------------
bob.enabled                            | If BOB is enabled. (default: false)
bob.address | Local address. Defaults to `127.0.0.1`. Keep BOB on loopback.
bob.port | TCP port, default 2827. Requires `bob.enabled=true`.
bob.allowgetkeys                       | Allow the BOB `getkeys` command to return a destination's private keys. Fail-closed by default. BOB is a loopback-only legacy extra and accepts local peers only.

In `start`, `inhost` and `outhost` accept IPv4/IPv6 literals or a bounded
ASCII hostname; command handlers store the operand and validate or resolve it
when `start` runs. Literals keep the historical synchronous behavior;
hostnames resolve asynchronously with an 8-second bound before the
destination, tunnel or proxy is created. A timeout, resolution failure,
client teardown or channel stop cancels and retires the resolver.
Malformed names and `.i2p`/`.i2p.alt` destinations are rejected without
a system DNS lookup. The configured names remain visible in `status`
and command sessions remain loopback-only and same-user restricted. The
`sam.address` and `bob.address` listener bind options remain literal IP
addresses; this resolver applies only to per-command forward endpoints.

### I2CP interface

Option                                 | Description
-------------------------------------- | --------------------------------------
i2cp.enabled                           | If I2CP is enabled. (default: false; enable explicitly)
i2cp.auth                              | Require application tokens from `i2cp.auth` on TCP. Defaults to false.
i2cp.tls                               | Require [listener TLS](#listener-tls). Defaults to false.
i2cp.authstrict                        | Authenticate with GetDate before CREATE. Defaults to true.
i2cp.address | Listen address, default `127.0.0.1`. Android also supports an abstract local socket name.
i2cp.port | TCP listen port, default 7654. Local sockets do not use a TCP port.
i2cp.maxconnections | Concurrent control connections. Zero (default) selects 50, capped at 2048.
i2cp.maxsessions | Concurrent sessions. Zero (default) selects 512, capped at 4096.
i2cp.singlethread                      | If false every I2CP session runs in own thread. (default: true)
i2cp.inboundlimit                      | Client inbound limit in KBps to return in BandwidthLimitsMessage. Router's bandwidth if 0. (default:0)
i2cp.outboundlimit                     | Client outbound limit in KBps to return in BandwidthLimitsMessage. Router's bandwidth if 0. (default:0)

Set `i2cp.messageReliability` in the client's session options. The
daemon does not register it as an `i2pd.conf` key. The primary session
requests delivery status by default. Subsessions inherit its choice.

Use the [local provisioning procedure](#provision-local-application-tokens)
with `i2cp` as the service. Install the generated `i2cp.auth` as a regular
private file in the router data directory; keep the `i2cp-clients` staging
directory out of the router data directory. SAM and I2CP verifiers are
independent.
Set the application's `i2cp.username` and `i2cp.password` through
its private settings. Java clients can repeat both fields in the
signed SessionConfig. The authenticated principal cannot change.
Authentication does not encrypt the local TCP connection.

With authentication enabled, the default first message is GetDate
with a version string and an options mapping. Setting
`i2cp.authstrict=false` also permits a signed CreateSession as the
first message with both fields. Neither mode permits lookups or
bandwidth queries before authentication. Reconnects require a new
login. BlindingInfo records on authenticated connections are scoped
to that connection and its subsessions. Create a destination before
requesting a blinded lookup in this mode.

#### I2CP message delivery status

Sessions report the complete Java-compatible MessageStatus table (0..23).
0 Available is incoming-only; 1 Accepted is the nonterminal admission notice;
2..23 are terminal:

| Code | Status |
|---|---|
| 0 | Available (incoming only) |
| 1 | Accepted |
| 2 | BestEffortSuccess |
| 3 | BestEffortFailure |
| 4 | GuaranteedSuccess |
| 5 | GuaranteedFailure |
| 6 | LocalSuccess |
| 7 | LocalFailure |
| 8 | RouterFailure |
| 9 | NetworkFailure |
| 10 | BadSession |
| 11 | BadMessage |
| 12 | BadOptions |
| 13 | Overflow |
| 14 | SendFailureExpired |
| 15 | LocalLeaseSet |
| 16 | NoLocalTunnels |
| 17 | UnsupportedEncryption |
| 18 | DestinationFailure |
| 19 | BadLeaseSet |
| 20 | ExpiredLeaseSet |
| 21 | NoLeaseSet |
| 22 | MetaLeaseSet |
| 23 | Loopback |

Reserved SEND option flags outside the defined Java mask return BadOptions;
reliability hint bits are counted but cannot override the session's
`i2cp.messageReliability` setting. With `i2cp.messageReliability=none`, no
outbound status frames are emitted while payload delivery continues.

Each session retains at most 256 unsettled deliveries, indexed by a CSPRNG
correlation token (never colliding with publication tokens) and by
generation/nonce. A token settles at most once: a matching ElGamal
DeliveryStatus clove or ECIES ratchet ACK reports GuaranteedSuccess, while the
bounded deadline reports SendFailureExpired before tunnel handoff or
BestEffortFailure after it. Late or duplicate reports are ignored. Local
destination delivery happens before tunnel readiness and reports
LocalSuccess/LocalFailure; sending to the same session reports Loopback; a
missing or expired LeaseSet and missing local tunnels report their specific
terminal codes. BestEffortFailure and NetworkFailure remain client retry
hints, not a second native settlement. Client handling of individual delivery statuses can differ; check the status
in the client you use.

### I2PControl interface

Option                                 | Description
-------------------------------------- | --------------------------------------
i2pcontrol.enabled                     | If I2P control is enabled. (default: false)
i2pcontrol.address | Listen address, default `127.0.0.1`. Use a private socket path for a Unix listener.
i2pcontrol.port | TCP port, default 7650. Zero selects a Unix socket on supported systems.
i2pcontrol.password                    | Legacy plaintext input used only when the `i2pcontrol.passwd` artifact is absent (default: itoopie); otherwise the hashed artifact is the sole authority
i2pcontrol.cert                        | I2P control HTTPS certificate file name. (default: i2pcontrol.crt.pem)
i2pcontrol.key                         | I2P control HTTPS certificate key file name. (default: i2pcontrol.key.pem)

For a Unix socket, set `port = 0` and use an absolute path in a
directory writable only by the service user. The service checks its
credentials and TLS context before opening the listener. It restricts
the socket to mode `0600` and checks the connecting user's identity.
Use a private password even on loopback. A restart invalidates existing
tokens. Authenticate again after reconnecting.

If a socket path is already in use, check for another running instance.
The listener refuses to replace ordinary files, links, live sockets and
endpoints it cannot identify. Only a refused connection to the same
owned socket permits stale-path cleanup. Never use a shared writable
directory for the socket.

The TLS certificate/key pair configured by `i2pcontrol.cert` and
`i2pcontrol.key` is provisioned input. Existing leaves are never overwritten
or replaced: a complete pair must contain one valid certificate PEM and one
matching, unencrypted private-key PEM; each leaf must be a private,
single-link regular file owned by the service user (`0600` or `0400` on
POSIX, a protected private DACL on Windows) and bounded in size. Symlinks,
hardlinks, nonregular files, foreign ownership, lax permissions, trailing PEM
data, malformed or encrypted input, and mismatched pairs fail startup closed.
Only when both leaves are absent in direct storage mode does the service
create a new self-signed pair with create-only private publication (`0600`);
a partial pair is never completed by creating the missing leaf. With
`privsep.artifacts` delegated storage remains read-only and requires a
pre-provisioned pair. Certificate diagnostics are fixed and never include
paths, key material or provider error text.

The administrative password is stored in the private fixed leaf
`i2pcontrol.passwd` (maximum 1,024 bytes). The native record is one
LF-terminated canonical line:

```text
openi2pd-i2pcontrol-v1 pbkdf2-hmac-sha256 <iterations> <salt> <key>
```

Salt is 16 bytes and key is 32 bytes, both in canonical lowercase hex.
Iterations are canonical decimal in 100000..2000000 (default 600000). The
format is PBKDF2-HMAC-SHA256 and is deliberately **not byte-compatible** with
Java `I2PControl.conf` bcrypt (`$2a$10$`), because OpenSSL and LibreSSL do not
provide bcrypt. A present artifact is the only authority; malformed, unsafe,
oversized or unreadable artifacts fail startup and never fall back to
plaintext. The legacy `i2pcontrol.password` value is migration input only while
the artifact is absent, and it is cleansed after deriving the in-memory
credential. Passwords are bounded UTF-8 of 1..256 bytes with no NUL or C0/C1
controls; empty, default and invalid values are refused for runtime changes.
The default password requires a loopback TCP listener or a peer-authenticated
local socket.

A password change writes atomically with private permissions (or through
delegated storage artifact kind 14), clears existing authentication tokens, and
returns the Java-compatible boolean `SettingsSaved` member in the I2PControl
response (`true` only when a new credential was persisted, `false` for
unchanged or runtime-only responses). If the write fails, the previous artifact
is re-read: an intact prior state keeps authentication available, while a
changed or unverifiable state locks further authentication and password changes
until restart. With `privsep.artifacts=true` the credential uses data-worker
kind 14/read class 21; the I2PControl TLS certificate/key pair remains a
separate pre-provisioned control input. Passwords, derived keys, salts and
artifact contents are never logged.

### UPNP

Option                                 | Description
-------------------------------------- | --------------------------------------
upnp.enabled                           | Enable or disable UPnP. Default false for the CLI and true for the Windows GUI and Android app when UPnP is available. Android builds ship `upnp.enabled = true`; Android 17+ also requires the local-network runtime permission.
upnp.name                              | Name OpenI2Pd appears in UPnP forwardings list. (default: openi2pd)

### Cryptography

Option                                 | Description
-------------------------------------- | --------------------------------------
precomputation.elgamal | Boolean. The registered default is false on x86-64 and true elsewhere. At daemon startup with legacy SSU off, implicit precomputation is disabled on all architectures. An explicit setting takes precedence.

### Reseeding

Option                                 | Description
-------------------------------------- | --------------------------------------
reseed.verify                          | SU3 signatures are mandatory. Remove the option or set it to true. A legacy false setting prevents startup. This applies to local and downloaded SU3 bundles.
reseed.urls                            | Reseed URLs, separated by comma; the built-in mainline list is used when unset and begins with `https://reseed.tidepeers.org/`
reseed.yggurls                         | Reseed Yggdrasil's URLs, separated by comma; the built-in list is used when unset
reseed.file | Local `.su3` path or HTTPS URL for reseeding. Empty by default.
reseed.zipfile | Local `.zip` path for reseeding. Empty by default.
reseed.threshold | Request a reseed below this number of known routers. Unsigned 16-bit integer, default 25.
reseed.disable                         | Disable reseed: no automatic or administrative RouterInfo bootstrap. (default: false)
i2p.noReseed                           | Alias for `reseed.disable`. (default: false)
reseed.proxy | Optional proxy URL, empty by default. Use `http://` (default port 80) or `socks://` (default port 1080). The HTTPS reseed connection runs through this proxy.
reseed.floodfill | Ignored legacy string. Leave empty.
reseed.followredirect                  | Follow redirects when reseeding from URLs (default: false)

Reseed trust files follow Java's directory split: signer certificates are
loaded from `certificates/reseed/*.crt`, and operator revocation lists from
`certificates/revocations/*.crl`. A legacy `.crl` file placed under
`certificates/reseed` is still accepted for compatibility, but `.crt` files
under `certificates/revocations` are ignored. Both directories are compared
as complete manifests before a new trust snapshot is published; malformed,
unreadable or out-of-window trust files fail closed. The bundled inventory
includes `operator_at_tidepeers.org.crt` (for the new default source) and the
renewed `creativecowpat_at_mail.i2p.crt`. These additions follow the Java
master reseed inventory; the pinned compatibility target remains Java 2.14.1.
Reseed results depend on your network path and the configured sources.

### Operator blocklist

The optional offline region filter is independent of the plain blocklist.
Place a licensed, verified table in `regions.txt` under the data directory
before startup. Preserve the supplier's attribution. Use one uppercase
two-letter code, one space and one numeric network per LF-terminated row,
for example `XY 192.0.2.0/24`. Use disjoint IPv4 or IPv6 networks with no
host bits. The limits are 16 MiB and 262144 rows.

Set `blocklist.regions` to comma-separated codes and
`blocklist.regionsha256` to the lowercase SHA-256 of the entire file,
obtained from a trusted source. Both empty disables this filter. A
missing selected code, malformed table or digest mismatch blocks startup.
The operator controls data freshness by replacing the file and digest
together before restart. The TUI and Android report the loaded prefix
count. No queries are sent or stored. Unknown addresses are unaffected.
Inaccurate data can exclude unrelated peers and reduce path diversity.
This filter applies to the router's operator address checks, not to
unrelated applications or general network traffic.

The router loads the blocklist before netDb reads cached RouterInfos.
An explicit `ADMIN BLOCKLIST-RELOAD` reads only the path fixed at startup.
There is no file watcher. The Java-compatible text format accepts
one IPv4 address, IPv4 range (`a.b.c.d-a.b.c.d2`), IPv4 CIDR (mask 3..32),
an IPv6 literal written with `;` instead of `:`, or a 44-character base64
router hash per line. `#` in column 1 starts a comment and an optional
`reason:` prefix before the last `:` is kept only for diagnostics. Hostnames
are skipped without DNS resolution and IPv6 ranges are not supported.

Use a trusted directory and replace the file atomically. The final component
must be a regular file with one link. Relative paths cannot traverse a parent
directory. OpenBSD requires the original read permission under unveil.
The loader accepts up to 16 MiB and lines up to 1024 bytes. At startup,
malformed lines are skipped. A reload requires a final newline, at least
one effective rule and no malformed or over-capacity entries. A failed
reload keeps the previous snapshot. Disable the list at startup to clear
all rules. New admissions use the new rules, existing connections remain
open, and a skipped cache file is reconsidered on the next startup.

Option                                 | Description
-------------------------------------- | --------------------------------------
blocklist.enable                       | Read the operator blocklist at startup and allow explicit reload. (default: true)
blocklist.file                         | Blocklist path, relative to the data directory unless absolute. (default: blocklist.txt)
blocklist.detail                       | Sample rejected lines in memory during parsing. Log only aggregate counts. (default: false)
blocklist.regions                      | Comma-separated uppercase region codes from the local licensed `regions.txt` table; no network lookup is performed (default: empty/disabled).
blocklist.regionsha256                 | Lowercase SHA-256 of the entire `regions.txt` table; mismatch, malformed rows or a missing selected code fail closed at startup.

Runtime router bans added from the TUI (`ADMIN NETDB-BAN`) are held in memory
only and are cleared when the daemon restarts.

### Sybil analysis options

Bounded periodic Sybil scoring is implemented natively from Java 2.14.1
formulas over an immutable NetDb snapshot (floodfills by default). It is
memory-only, never edits the operator blocklist and resolves no hostnames.
Scoring covers IPv4/IPv6 concentration, local network proximity, closest
floodfill pairs, routing-key/self proximity, family status,
version/capabilities, runtime bans, and floodfill profile first-heard and
24-hour lookup-failure rates. Opt-in blocking applies timed bounded
router-hash bans and exact literal-address bans (IPv4/IPv6, excluding
own/reserved/private/loopback/multicast addresses); hostnames are never
resolved or blocked. Optional Java-compatible persistence stores gzipped
reports under `sybil-analysis/results/sybil-<epoch>.txt.gz` and merges a
canonical `sybil-analysis/blocklist-sybil.txt` with five-minute load grace.
Persistence is opt-in, uses the installed artifact/private-input
capabilities, fails closed without direct fallback when delegation fails,
and never logs hashes, addresses or operands. The runtime ban tables remain
memory-only; loaded/persisted records only seed or merge those bounded
tables and never modify the operator blocklist.

Option                                 | Description
-------------------------------------- | --------------------------------------
sybil.frequencyhours                   | Hours between bounded periodic analyses; `0` disables and any nonzero value is clamped to at least 1 hour (default: 24).
sybil.threshold | Minimum score for reporting and optional blocking. Decimal number, default 50. Values below 12.01 are raised to 12.01.
sybil.analyzeall                       | Score all known routers instead of floodfills only (default: false).
sybil.enableblocking                   | Opt in to timed router-hash and exact-address bans for entries at/above threshold; the in-memory tables are bounded and never write the operator blocklist (default: false).
sybil.blockhours                       | Sybil ban duration in hours, clamped to 1-720 (default: 168).
sybil.persistreports                   | Persist bounded gzipped analysis reports and resume persisted cadence (default: false).
sybil.retentionhours                   | Hours to retain persisted reports; 0 never deletes, nonzero clamps to 1-8760 with effective age max(age, 2*frequency) and a 60 s floor (default: 0).
sybil.loadblocklist                    | Load canonical `blocklist-sybil.txt` entries at startup through the bounded no-DNS eligibility policy; applied even when scheduled analysis is disabled (default: false).
sybil.persistblocklist                 | Merge accepted threshold hash/address bans into `blocklist-sybil.txt` using max-expiry merge and fail-closed artifact writes (default: false).

Profile first-heard timestamps and two 24-hour lookup counters are scalar
fields in the existing peer-profile INI; legacy profiles without them
initialize conservatively on load. The exact-address ban tables are
bounded separately (1024 IPv4, 256 IPv6) and never evict unexpired bans.
The first run waits at least 15 s and the 75-minute minimum-uptime delay
from Java scheduling; persisted reports resume the latest epoch plus the
configured interval. The TUI requests a background analysis with
`ADMIN SYBIL-RUN` or `ADMIN SYBIL-RUN ALL`. Only one analysis can run at a
time. The `SYBIL [limit]` request returns a bounded plain-text report.
These are control protocol messages. Report and blocklist files are
written only when their respective persistence options are enabled.

### Addressbook options

Option                                 | Description
-------------------------------------- | --------------------------------------
addressbook.enabled                    | Enable or disable AddressBook. (default: true)
addressbook.defaulturl | Initial address book URL. Defaults to `http://shx5vqsw7usdaunyzr2qmes2fq37oumybpudrd4jjj4e4vk4uusa.b32.i2p/hosts.txt`.
addressbook.subscriptions | Comma-separated subscription URLs, default `http://reg.i2p/hosts.txt`. The initial URL is separate. Check for an overriding `subscriptions.txt` in the data directory.
addressbook.updateintervalhours        | Automatic subscription refresh interval in hours, 1–168 (default: 12).
addressbook.hostsfile | Export path for addresses in `hosts.txt` format. Empty by default. Requires `persist.addressbook=true`. Keep the file private.

`subscriptions.txt` follows Java's subscription parser: a line whose first
character is `;` is a full-line comment and `#` starts a comment anywhere on
the line, including after a URL. HTTPS subscriptions now use verified TLS with
a 1.2 minimum, mandatory `verify_peer`, SNI and hostname verification, and the
required system trust store. Optional operator trust anchors under
`certificates/ssl` accept regular `.crt`, `.pem`, `.cer` or `.der` files only;
symlinks, hardlinks, invalid certificates or unavailable/invalid anchors fail
closed, and input is bounded to 64 files, 256 entries, 256 KiB per file and
1 MiB total. At most five I2P-only redirects are followed (HTTP and HTTPS
schemes only; HTTPS-to-HTTP downgrade is refused, HTTP-to-HTTPS upgrade is
allowed), with normalized paths and no fragments, whitespace or control
characters. ETag/Last-Modified metadata, entry origins and retry state remain
bound to the original source identity and label, and conditional validators
are sent only to the original source. There is no CRL processing for
subscription TLS and no cleartext fallback.

Keep subscription downloads within 5 MiB and local host imports within
32 MiB. A single host line can occupy at most 8 KiB. An incomplete read
or oversized batch can prevent publication. Check the source file,
available space and permissions before retrying. If the storage service
cannot confirm an index change, restart after restoring access and check
the current binding before repeating the operation. Keep the address
book directory and its source records together when restoring a backup.

Subscription offers that conflict with an existing name are kept in the
bounded `addressbook/merge-conflicts.txt` sidecar (at most 200 rows, 8 per
name, 512 KiB) with a sanitized source host label. The existing binding is
never changed automatically. TUI Destinations (`c`) exposes the list and
requires confirmed `ADOPT` or `KEEP` resolution; adopted entries use the
normal explicit replace authority (including alternative-destination checks)
and dismissed rows never write a tombstone or change the current origin.
Android exposes the same revision-fenced conflict review and confirmed
adopt/keep actions through its closed review allowlist.

### Limits

Option                                 | Description
-------------------------------------- | --------------------------------------
limits.transittunnels | Unsigned 32-bit count. Startup uses 25000 by default, doubled for a floodfill only when the option is absent. Explicit values below 2 become 2. To refuse transit tunnels at startup, set the global `notransit = true`.
limits.openfiles | Unix soft descriptor limit, integer 0–65535. Default 0 keeps the inherited setting. Values above the hard limit produce a log error and leave the limit unchanged.
limits.coresize | Unix soft core dump limit in KiB, unsigned 32-bit integer. Default 0 keeps the inherited setting. To prohibit dumps, also check the service manager's policy. Dumps may include private keys.
limits.zombies | Decimal tunnel creation success percentage, default 0. Below this threshold netDb retains more peer records and skips pressure-based expiry. This setting does not set a tunnel lifetime.

For example, to request 8192 file descriptors on Unix, first verify
that the service's hard limit permits it. Add the following setting to
the existing section or create the section once.

```ini
[limits]
openfiles = 8192
```

Restart and check the log for limit errors. Restore `openfiles = 0` and
restart to return control to the service manager.

### Trust options

Option                                 | Description
-------------------------------------- | --------------------------------------
trust.enabled | Boolean, default false. Enable the following startup settings.
trust.family | Comma-separated family names, default empty. Use names known to the local family registry, without spaces around commas.
trust.routers | Comma-separated I2P Base64 router identity hashes, default empty. These identify routers rather than application destinations.
trust.hidden | Boolean, default false. Request hidden router mode. This does not conceal all network activity.

With trust enabled, a direct peer may match either list. Startup refuses
unknown families, ambiguous or noncurrent anchors and malformed entries,
even alongside valid ones. Use canonical padded I2P Base64 for each
nonzero 32-byte router hash. Empty lists leave routing unrestricted,
including when only hidden mode is requested. Disabling trust clears both
lists and resets hidden mode at the next initialization.

### Exploratory tunnels

Option                                 | Description
-------------------------------------- | --------------------------------------
exploratory.inbound.length             | Exploratory inbound tunnels length. (default: 2)
exploratory.inbound.quantity           | Exploratory inbound tunnels quantity. (default: 3)
exploratory.outbound.length            | Exploratory outbound tunnels length. (default: 2)
exploratory.outbound.quantity          | Exploratory outbound tunnels quantity. (default: 3)

### Shared local destination

Option                                 | Description
-------------------------------------- | --------------------------------------
shareddest.inbound.length              | Shared local destination inbound tunnels length. (default: 3)
shareddest.inbound.quantity            | Shared local destination inbound tunnels quantity. (default: 3)
shareddest.outbound.length             | Shared local destination outbound tunnels length. (default: 3)
shareddest.outbound.quantity           | Shared local destination outbound tunnels quantity. (default: 3)
shareddest.i2cp.leaseSetType           | Shared local destination's LeaseSet type. (default: 3)
shareddest.i2cp.leaseSetEncType | Ordered encryption types. See the [provider-dependent defaults](#http-proxy).
shareddest.i2cp.leaseSetSecret         | Optional encrypted LeaseSet blinding secret as base64 of 1..255 printable UTF-8 bytes (no C0/DEL/C1 controls). Secret-blinded b33 addresses carry the secret flag, the value is never logged, there is no automatic rotation, and changing it changes the published address/store key. Read at startup; restart to change. Keep secrets in a protected file.
shareddest.i2p.streaming.profile       | Shared local destination bandwidth usage profile. (default: 2)
shareddest.i2p.streaming.limitAction   | Shared destination streaming refusal action: `reset`, `drop`, `http`, `http503` or a bounded custom HTTP response
shareddest.i2cp.enableAccessList       | Shared destination streaming access-list enable flag (true/false or 1/0)
shareddest.i2cp.enableBlackList        | Shared destination streaming blacklist enable flag (true/false or 1/0)
shareddest.i2cp.accessList             | Shared destination streaming peer list

### Streaming access and rejection policy

The router-wide immutable startup snapshot `i2p.streaming.blacklist` rejects
matching peers before any streaming connection is admitted. There is no
runtime reload.

Option                                 | Description
-------------------------------------- | --------------------------------------
i2p.streaming.blacklist                | Router-wide immutable startup streaming blacklist, separated by comma, semicolon or whitespace. Lists exceeding 64 KiB, 4096 entries or 1024 bytes per token fail closed and deny all peers. Entries may be hashes, base64 destinations, `.b32.i2p` names or locally resolvable `.i2p` names (local address book only; never a query or clearnet lookup).

Per-destination `i2cp.enableAccessList`, `i2cp.enableBlackList`,
`i2cp.accessList` and `i2p.streaming.limitAction` apply to the HTTP proxy,
SOCKS proxy, shared destination and individual tunnels/sessions (prefixed as
above or passed as I2CP options). Enabling both access and blacklist flags puts
every token in the blacklist and leaves the access list empty, denying all
peers, matching Java. An oversized list fails closed. Access-list and
blacklist denials happen before all throttle and connection counters and are
always silent regardless of `limitAction`. Filter denials follow the effective
`limitAction` and carry `Retry-After: 0` in HTTP replies; `limitAction` accepts
`reset` (default), `drop`, `http` (429), `http503` or one bounded custom
HTTP/1.x response. Port 443 forces reset except explicit `drop`. Partial
reconfiguration preserves the existing access policy.

### Time sync

Option                                 | Description
-------------------------------------- | --------------------------------------
nettime.enabled                        | Enable NTP sync. (default: false)
nettime.ntpservers | Comma-separated NTP hosts. Defaults to `0.pool.ntp.org,1.pool.ntp.org,2.pool.ntp.org,3.pool.ntp.org`.
nettime.ntpsyncinterval                | NTP time sync interval in hours. (default: 72)
nettime.frompeers                      | Sync clock from transport peers (default: true)

### Network information persist

Option                                 | Description
-------------------------------------- | --------------------------------------
persist.profiles                       | Enable peer profile persisting to disk. (default: true)
persist.addressbook                    | Save full addresses on disk (default: true)
persist.netdbinterval                  | NetDb persist interval in seconds, clamped to 15–7200 at startup (default: 60)

### Meshnets transports

Option                                 | Description
-------------------------------------- | --------------------------------------
meshnets.yggdrasil                     | Support transports through the Yggdrasil (default: false)
meshnets.yggaddress | Local Yggdrasil address to publish when `meshnets.yggdrasil=true`. Empty by default.

### Legacy keys

The parser still recognizes `ntcp`, `ssu` (both false), `ntcpproxy` (empty)
and `reseed.floodfill` (empty). These do not enable first-generation
transports or select reseed peers. Use the NTCP2, SSU2 and reseed sections.
Deprecated compatibility options include `websockets.enabled` (false),
`websockets.address` (empty), `websockets.port` (0), `cpuext.aesni` (true),
`cpuext.avx` and `cpuext.force` (both false). Omit them from new files.
The old limits `limits.ntcpsoft` (0), `limits.ntcphard` (0) and
`limits.ntcpthreads` (1) are ignored. Use `ntcp2.maxsessions` for current
session limits. Windows also ignores the `svcctl` string.

### Windows-specific options

Option                                 | Description
-------------------------------------- | --------------------------------------
insomnia | Request that Windows stay awake while the router runs. Defaults to false.
close | GUI close action. Choose `minimize`, `exit` or `ask` (default).

### OpenBSD sandbox

Keep both protections enabled. Review the [OpenBSD sandbox checks](../security/openbsd-validation.md)
before customizing a policy. Invalid policy files can prevent startup.

Option | Description
--- | ---
openbsd.pledge_enabled | Apply the pledge policy (default true).
openbsd.unveil_enabled | Restrict filesystem access with unveil (default true). Requires `openbsd.pledge_enabled=true`.
openbsd.pledge_file | Optional policy file path, empty by default. Select a subset of the runtime promises while retaining those required by enabled features. Empty, malformed, unknown or forbidden selections such as `exec`, `error` and `id` prevent startup. Select `proc` only if already in the runtime set.
openbsd.unveil_file | Optional path to an additional unveil list, empty by default. Each listed path must be absolute, contain no NUL bytes and never resolve to `/`.

### Linux and OpenBSD job control

Option                                 | Description
-------------------------------------- | --------------------------------------
unix.handle_sigtstp                    | Handle SIGTSTP and SIGCONT signals. (default: false)

With `unix.handle_sigtstp=true`, sending `SIGTSTP` (usually Ctrl+Z in the
foreground terminal) takes the transports offline. Send `SIGCONT` to the
same process to bring them back online. Allow time to rebuild expired tunnels.

## Local address book

The router reads `addressbook/local.csv` under the data directory.
A router hosting a second-level name can answer requests for its subdomains.
This lookup uses a router-specific datagram exchange. Clients should not assume other implementations support it.

## SAM account rotation

From the private POSIX directory containing `sam.auth`, run the source utility
from the checkout by its absolute path with `rotate USER` or `revoke USER`:

```sh
perl /path/to/openi2pd/tools/scripts/provision-client-auth.pl rotate USER
```

The utility is not installed; only `i2pdctl` is installed from
`tools/scripts/`. Deliver a new `sam-rotation/USER.token`
privately and retire the staging directory before another rotation. Revocation
cannot remove the last account. Request SAM reload on the Status tab (K)
or in Android runtime administration. Check for an increased revision.
A malformed candidate leaves the old accounts active.

## Policy and forwarding details

`socksproxy.outproxytype` (tunnel key `outproxytype`) defaults to `auto`.
This selects SOCKS5 for an I2P outproxy and the local route otherwise.
Explicit `socks5` and `connect` require an I2P outproxy. The remote
handshake allows 30 seconds, SOCKS5 without authentication or HTTP
CONNECT with status 200. A refusal does not authorize direct fallback.

Tunnel filters can use the Java explicit list suffix
`file tunnel-filter.b32`. Provision the private file under the data root
before previewing the configuration. The list is limited to 16 KiB and
256 entries. Review a new preview after replacing it.

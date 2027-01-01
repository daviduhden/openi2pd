<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperable client protocols.
-->

# Client protocols

## SAM

The [SAM bridge](https://github.com/daviduhden/openi2pd/blob/main/libi2pd_client/SAM.h) negotiates versions 3.0
through 3.3. On a configured listener, send a newline-terminated greeting
and read the reply before issuing session commands. For example,

```text
HELLO VERSION MIN=3.2 MAX=3.3
HELLO REPLY RESULT=OK VERSION=3.3
```

The first line comes from the client. A valid range with no common
version returns `RESULT=NOVERSION`. A successful greeting establishes
the command version only. Create the session before opening additional
connections for `STREAM CONNECT`, `STREAM ACCEPT` or `STREAM FORWARD`.
Keep the session connection open and protect any private destination in
its replies.

In the native bridge, a successful `STREAM CONNECT` reply follows
stream establishment. A client may send initial bytes alongside the
command. The bridge keeps those bytes until the handshake completes
and discards them on failure. An explicit packet signature must pass
verification before a new identity, delegated verifier, packet size,
delay request or acknowledgment changes the stream state. This rule
also applies to a retransmitted connection request.

For numeric bounds, the Java 2.14.1
[version comparator](https://github.com/i2p/i2p.i2p/blob/i2p-2.14.1/core/java/src/net/i2p/util/VersionComparator.java)
orders equal prefixes by component count. Thus `MIN=3.3.0` excludes 3.3.
The [handler factory](https://github.com/i2p/i2p.i2p/blob/i2p-2.14.1/apps/sam/java/src/net/i2p/sam/SAMHandlerFactory.java)
compares 3.0 as `3` against the upper bound only, so `MIN=3.0 MAX=3`
selects 3.0. Native bounds must contain decimal components separated by
dots. Legacy SAM 1 and 2 fall outside the native range.

The pending differential probe `tests/interop/sam-version-probe.pl` takes
the Java TCP port followed by the native TCP port. Provide two
isolated, credential-free bridges on `127.0.0.1` and
record the implementation and revision behind each listener. Each case
opens a fresh connection to each bridge, sends the same greeting, and
compares both replies with the expected version or refusal. Keep the TSV
output and exit status. This covers negotiation only. Session setup and
bidirectional payload delivery require separate evidence.

From 3.2 onward, account for `FROM_PORT` and `TO_PORT` in peer headers.
RAW sessions can request protocol and port headers. Subsession commands
require 3.3. Parse payloads by length so embedded newlines remain data.
See [SAM command handlers](https://github.com/daviduhden/openi2pd/blob/main/libi2pd_client/SAM.cpp).

## I2CP

The [binary client interface](https://github.com/daviduhden/openi2pd/blob/main/libi2pd_client/I2CP.cpp) handles
session configuration, HostLookup, BlindingInfo, LeaseSet signing requests
and application messages. The reported client version affects LeaseSet
creation. Clients reporting 0.9.7 or later can receive variable lease
requests. Older clients and clients omitting the version use the legacy
type 21 request. Match responses to the active session and its requested
leases. A delayed response may arrive after a retry or session replacement.

Message status depends on the reliability setting. In particular, avoid
waiting for a normal sequence of delivery notifications when requesting
`reliability=none`. Test successful receipt at the remote destination.

## Streaming and datagrams

Streaming uses signed connection setup, a receive window, retransmission,
and distinct close and reset paths. Datagram1, Datagram2, Datagram3 and
RAW have different sender and authentication semantics. Treat RAW payloads
as untrusted. A SAM frame limit may be lower than the underlying I2P
message limit.

The stream's verified connection signature establishes its signing
identity. A route refresh cannot silently replace that delegation.
Streaming, Datagram and I2CP can share a garlic route. A cached route
expires with the signed LeaseSet even when the selected tunnel lasts
longer. The recipient checks a shared lease's gateway, tunnel ID and
end date against its current record. A blinded destination keeps its
lookup mode across expiry. If a provisioned secret is unusable, the
refresh fails without a public lookup.

The client selects the blinded lookup's UTC date once. It checks the
signed outer publication and store key against that date even if the
response arrives after midnight. An application can abandon its own
wait without withdrawing other clients' interest in the same lookup.
The native registry admits at most 4,096 concurrent lookups per local
destination and 256 callbacks per lookup. A local refusal leaves the
remote destination's failure count unchanged.

The [Streaming packet format](https://i2p.net/en/docs/specs/streaming/)
allows four-byte sequence numbers and up to 255 negative acknowledgments.
The native receiver keeps reordered packets while waiting for the first
missing data packet. An obsolete ACK or resend timer cannot spend the
retry budget of a later wait. See the [tunnel options](../user-guide/tunnels.md)
for local window and delay bounds. Compare independent implementations
under reordering and loss before drawing conclusions about throughput.

Datagram queues are bounded per peer. A reply is accepted only for
the active request. Removing a session retires that request and its
pending messages. A later send from the same destination can use a
new session without replaying the old queue.

Datagram2 and Datagram3 option blocks are parsed strictly like Java
`DataHelper.readProperties(enforceOrder=true)`: a zero-length mapping is
valid and yields no options, while each non-empty entry must be complete,
have a non-empty key in strictly increasing Java UTF-16 `String.compareTo`
order and be duplicate-free. Outgoing mappings use that same order.
Invalid input is rejected without partial option state, and Datagram1
rejects non-empty options.

## Proxies and service tunnels

HTTP, HTTPS CONNECT, SOCKS4/5, IRC and Streamr handlers expose local
services to applications. An outproxy changes where traffic leaves I2P.
Check the configured target and outproxy policy before sending sensitive
data. The [mixed proxy scenario](test-matrix.md) covers a subset of
these handlers.

The HTTP proxy serves the reserved `proxy.i2p` local host with fixed
replies (200 for `/`, 409 for `/add` or query-less `/b32`, 400 for query-bearing
`/b32`, 404 otherwise) before any lookup, without address-book, b32 or
blinding changes; CONNECT to that host is refused. Single-label clearnet
names are refused before resolution. Failed b32 lookups map to 502 for
ordinary/short names, 504 for a 52-character b32 label at the lookup
threshold and 400 for malformed labels, and a missing outproxy answers 503.
Proxy and HTTP tunnel response filtering strips `Set-Cookie` supercookies
whose `Domain` is exactly `i2p`, `b32.i2p`, `i2p.alt` or `b32.i2p.alt`.
These policies are implemented in the current source. The tightened mixed
proxy probe passed on the 4.3.0 commit `089cd1795` in run `53074756065` with
OpenSSL 3 and 4; that matrix does not by itself establish every policy detail
above.

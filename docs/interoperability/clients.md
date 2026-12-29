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

For numeric bounds, the Java 2.14.1
[version comparator](https://github.com/i2p/i2p.i2p/blob/i2p-2.14.1/core/java/src/net/i2p/util/VersionComparator.java)
orders equal prefixes by component count. Thus `MIN=3.3.0` excludes 3.3.
The [handler factory](https://github.com/i2p/i2p.i2p/blob/i2p-2.14.1/apps/sam/java/src/net/i2p/sam/SAMHandlerFactory.java)
compares 3.0 as `3` against the upper bound only, so `MIN=3.0 MAX=3`
selects 3.0. Native bounds must contain decimal components separated by
dots. Legacy SAM 1 and 2 fall outside the native range.

The pending differential probe `tests/interop/sam-version-probe.pl` takes
the Java TCP port followed by the native TCP port. The supervisor must
provide distinct, isolated, credential-free bridges on `127.0.0.1` and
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

## Proxies and service tunnels

HTTP, HTTPS CONNECT, SOCKS4/5, IRC and Streamr handlers expose local
services to applications. An outproxy changes where traffic leaves I2P.
Check the configured target and outproxy policy before sending sensitive
data. The [mixed proxy scenario](test-matrix.md) covers a subset of
these handlers.

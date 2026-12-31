<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: SAM.

Documents project documentation.

-->

# SAM interface

SAM (Simple Anonymous Messaging) is the language-neutral client bridge.
The upstream protocol is documented in the
[SAM v3 specification](https://i2p.net/en/docs/api/samv3).

## Supported versions

openi2pd advertises and negotiates versions **3.0 through 3.3**. Legacy SAM 1
and 2 are outside the native range. Send a newline-terminated
`HELLO VERSION MIN=x.y MAX=x.y` greeting and read the reply before issuing
session commands. Version comparison is numeric by dot-separated components;
`MIN=3.0 MAX=3` selects 3.0 as in Java I2P 2.14.1. A valid range with no
common version returns `RESULT=NOVERSION`. SAM 3.2 adds `FROM_PORT`/`TO_PORT`
headers and RAW protocol/port headers; SAM 3.3 adds subsession `ADD`/`REMOVE`
and related commands.

## Session styles and limits

`SESSION CREATE` and `DEST GENERATE` accept the native `CRYPTO_TYPE`
parameter and the documented signature types. Session styles include
`STREAM`, `DATAGRAM`, `DATAGRAM2`, `DATAGRAM3` and `RAW`, with `MASTER` and
`PRIMARY`/`SUBSESSION` relationships where applicable.

Selected native bounds (see [SAM.h](https://github.com/daviduhden/openi2pd/blob/main/libi2pd_client/SAM.h)):

| Resource | Limit |
|---|---|
| Control connections | 64 |
| Pending `STREAM FORWARD` operations | 64 |
| Queued accepted streams per session | 50 |
| Pending datagram posts | 64 |
| Buffered UDP sends | 128 sends / 1 MiB |
| Stream send buffer | 65,536 bytes and 128 pending sends |
| `RAW SEND` payload | 32,768 bytes |
| `DATAGRAM SEND` payload | 31,744 bytes (and the datagram version/signature limit) |

Session creation, stream connect and datagram commands apply additional
per-operation bounds and timeouts. Socket idle connections expire after 3600
seconds. Keep private destination keys out of logs and replies.

## Compatibility checks

See [client compatibility](../../interoperability/clients.md) for framing,
version negotiation, subsession and RAW/datagram rules. SAM 3.3
session/subsession flows have prepared coverage and require a recorded mixed
run with Java 2.14.1; see
[interoperability validation](../../interoperability/validation.md).

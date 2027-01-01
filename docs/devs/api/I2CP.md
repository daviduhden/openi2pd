<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: I2CP.

Documents project documentation.

-->

# I2CP interface

I2CP is the Java I2P-compatible binary client protocol for destination and
session control. The upstream protocol is documented in the
[I2CP specification](https://geti2p.net/en/docs/protocol/i2cp).

I2CP is disabled by default (`i2cp.enabled=false`). Enable it explicitly and
keep the listener on loopback unless a reviewed access boundary exists.

## Supported behavior

The native service handles session configuration, HostLookup and BlindingInfo
messages, LeaseSet signing requests and application messages. The reported
client version affects LeaseSet creation: clients reporting `0.9.7` or later
can receive variable lease requests, while older clients or clients omitting
the version use the legacy type-21 request. Message status depends on the
requested reliability setting; `reliability=none` does not yield a normal
sequence of delivery notifications.

Selected native bounds (see [I2CP.h](https://github.com/daviduhden/openi2pd/blob/main/libi2pd_client/I2CP.h)):

| Resource | Limit |
|---|---|
| I2CP message length | 65,535 bytes |
| Send queue | 1 MiB |
| Receive records / bytes | 64 records / 1 MiB |
| Pending deliveries | 256 |
| Connections per destination | 50 default, 2048 maximum |
| Sessions per destination | 512 default, 4096 maximum |
| Subsessions | 4 |
| Consecutive lease failures before retry backoff | 5 |

Match responses to the active session and requested leases; a delayed response
can arrive after a retry or session replacement.

See [client compatibility](../../interoperability/clients.md) for session
behavior and [known differences](../../interoperability/known-differences.md)
for deliberate divergence. HostLookup and BlindingInfo option variants
remain pending mixed validation with Java 2.14.1.

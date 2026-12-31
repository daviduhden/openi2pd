<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Developer guide

For a first build, follow [Build and test openi2pd](../development/README.md).
For a code change, read [How the router works](../architecture.md) and
the [contribution guide](https://github.com/daviduhden/openi2pd/blob/main/CONTRIBUTING.md).

## Choose an integration boundary

| Goal | Start here | Check before shipping |
|---|---|---|
| Use an existing HTTP or SOCKS application | [User guide](../user-guide/getting-started.md) | Proxy settings and where names are resolved |
| Open streams or exchange messages from another process | [SAM](../devs/api/SAM.md) | Session style, negotiated version and error replies |
| Integrate a client protocol implementation | [I2CP](../devs/api/I2CP.md) | Destination ownership and supported messages |
| Maintain a legacy tunnel client | [BOB](../devs/api/BOB.md) | Enabled listener and command subset |
| Manage a router | [I2PControl](../devs/api/I2PControl.md) | Authentication and supported methods |
| Embed the native router | [libi2pd](../devs/api/libi2pd.md) | Startup order, callback lifetime and shutdown |

The [API reference](../devs/api/index.md) and
[protocol notes](../devs/i2pd-specifics.md) provide background. The
[protocol reference](../protocols/README.md) summarizes supported versions
and limits, and the [compatibility summaries](../compatibility/README.md)
cover Java I2P, platforms and known limitations. The terminal's
[local protocol](../tui-ipc.md) and the daemon's
[worker protocol](../security/ipc-protocol.md) serve different trust
boundaries. Neither is a general application API.

## Change a component

- Trace cross-process changes through [architecture decisions](../architecture/README.md)
  and [process capabilities](../security/process-capabilities.md).
- Follow [torrent architecture](../torrent/architecture.md) from control
  requests to storage. See [torrent tests](../torrent/testing.md) for fixtures.
- Check [Android native integration](../android-jni-status.md) before changing
  Java or native method signatures.
- Follow [source documentation conventions](../source-documentation.md) and
  [localization guidance](../i18n.md) for public interfaces and messages.
- Consult [upstream synchronization](../upstream-sync.md) when adapting a
  change from another implementation.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperability versions.
-->

# Version boundaries

| Identifier | Value | Meaning |
|---|---|---|
| Java reference | [2.14.1](reference.md) | Stable implementation selected for comparison |
| openi2pd | 4.2.0 | [Stable release](../releases/4.2.0.md#release-evidence) at `083c2f235` |
| Router wire/API version | `0.9.71` | Network compatibility advertised by this source tree |
| Network ID | 2 | Public I2P network. The isolated mixed test uses 42 |
| Internal IPC | 8 | Local worker protocol in [Protocol.h](https://github.com/daviduhden/openi2pd/blob/main/privsep/Protocol.h) |
| Historical release | v4.1.0 | Used wire version `0.9.70` |

A product release number alone does not determine the wire version.
For local components, check the per-message minimum in the
[IPC protocol](../security/ipc-protocol.md) and upgrade the daemon and
workers together. Features found only on Java development branches are
outside this stable comparison.

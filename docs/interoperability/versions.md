<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: interoperability versions.
-->

# Version boundaries

| Identifier | Value | Meaning |
|---|---|---|
| Java reference | [2.14.1](reference.md) | Stable implementation selected for comparison |
| OpenI2Pd | 4.3.0 | [Latest published stable release](../releases/4.3.0.md#release-evidence) at `089cd1795` |
| OpenI2Pd candidate | 4.3.1 | [Release preparation](../releases/4.3.1.md), publication pending; wire/API version unchanged |
| Router wire/API version | `0.9.71` | Network compatibility advertised by this source tree |
| Network ID | 2 | Public I2P network. The isolated mixed test uses 42 |
| Internal IPC | 8 | Local worker protocol in [Protocol.h](https://github.com/daviduhden/openi2pd/blob/main/privsep/Protocol.h) |
| Historical release | v4.1.0 | Used wire version `0.9.70` |

A product release number alone does not determine the wire version.
For local components, check the per-message minimum in the
[IPC protocol](../security/ipc-protocol.md) and upgrade the daemon and
workers together. Features found only on Java development branches are
outside this stable comparison.

## Comparison boundaries

* Stable [2.14.1](https://i2p.net/en/downloads/) remains the required
  target. The November 4 announcement and November 6 GitHub publication
  refer to the same [tag](../compatibility/java-i2p.md). Keep 2.14.0 as the
  previous stable comparison and 2.13.0 as historical corpus provenance.
* Development snapshot [ad5c5e916](https://github.com/i2p/i2p.i2p/compare/i2p-2.14.1...ad5c5e91689d1ac5c01c191598d21ef006e28b86)
  was 184 commits ahead. SAMHandlerFactory retained the asymmetric 3.0
  comparison. Track SAM Unicode handling, SSU retry timing, Streaming
  acknowledgments and netDb lookup policy separately from stable behavior.
* Java post-2.14.1 commit `ad5c5e91` is adapted statically in RouterInfo
  parsing and address selection: IPv6 literals containing an embedded
  IPv4 address are skipped, a concrete host family overrides conflicting
  address caps, every valid address candidate is considered with
  deterministic static-key/endpoint/published ranking, and Yggdrasil SSU2
  entries are diagnostic only and never selectable. The stable comparison
  target remains Java 2.14.1; this post-2.14.1 adaptation is source-level
  only and has no recorded mixed-run validation. See
  [netDb address selection](netdb.md#storage-and-selection).
* The [Android base repository](https://i2pgit.org/I2P_Developers/i2p.android.base)
  advertised HEAD `18e66758588f47c3b2c07559ceff4757075198f3`. This is a
  discovery reference only. Legacy SAM 1 and 2 remain outside native scope.

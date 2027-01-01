<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Compatibility and platform summaries

These pages summarize OpenI2Pd's compatibility position and link to the
detailed references. They describe the published 4.3.0 release, the 4.3.1
maintenance candidate where noted, and the current source tree; each page
names its evidence revision. A source path, fixture, or prepared test is not
evidence of a successful runtime exchange; retain the validation stage in
every claim.

| Topic | Summary | Detailed references |
|---|---|---|
| [Java I2P](java-i2p.md) | Target release, wire versions, protocol surface and evidence boundaries | [Interoperability reference](../interoperability/reference.md), [versions](../interoperability/versions.md) |
| [Feature parity](feature-parity.md) | Native equivalents for common I2P tasks and the limits of each surface | [Java I2P compatibility](java-i2p.md), [known limitations](known-limitations.md) |
| [Interoperability](interoperability.md) | Per-protocol checks, known differences and pending scenarios | [Wire interoperability](../interoperability/README.md), [known differences](../interoperability/known-differences.md) |
| [Supported platforms](supported-platforms.md) | Supported targets, experimental source ports and platform boundaries | [Packaging matrix](../packaging/COMPATIBILITY.md), [component matrix](../platforms/compatibility.md) |
| [Known limitations](known-limitations.md) | Intentional differences, unfinished isolation and pending validation | [Process capabilities](../security/process-capabilities.md), [security limitations](../security/limitations.md) |
| [Mail compatibility](mail.md) | Detailed optional mail client behavior | [Mail architecture](../architecture/mail.md) |
| [IRC compatibility](irc.md) | Detailed optional IRC client behavior | [IRC architecture](../architecture/irc.md) |

The compatibility pages are organized by question:

- Choosing an integration surface or deployment model: [feature parity](feature-parity.md)
  and [supported platforms](supported-platforms.md).
- Comparing behavior with another router: [Java I2P](java-i2p.md) and
  [interoperability](interoperability.md).
- Understanding deliberate differences or missing validation:
  [known limitations](known-limitations.md).
- Checking package, service or install status: [packaging compatibility](../packaging/COMPATIBILITY.md)
  and [platform compatibility](../platforms/compatibility.md).

For the native BitTorrent client, the detailed peer and metadata matrix is in
[I2PSnark compatibility](../torrent/snark-compatibility.md). For optional
desktop clients, provider selection and remaining platform limits are in
[platform capabilities](../architecture/platform-capabilities.md) and the
individual [mail](mail.md) and [IRC](irc.md) pages.

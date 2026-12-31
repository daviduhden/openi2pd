<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Limits of the comparison

* Native SAM targets version 3. A numeric range comparison does not imply
  support for Java's older major versions or nondecimal spelling.
* Deferred exploration routing is a local privacy decision. A peer can
  observe a lookup without learning why its sender selected a path.
* Java `MagnetURI` trims the legacy payload and drops arbitrary colon
  suffixes. Native input requires exact ASCII and, when present, a
  40-digit hexadecimal suffix. Export uses standard magnets.
* Piece ordering is private to the downloader. Peers need valid requests
  and correct content. Identical request sequences across clients are
  unnecessary, particularly when several pieces have equal availability.

See [known differences](../../../docs/interoperability/known-differences.md) for
other boundaries and [remaining work](remaining-work.md) for missing evidence.

A family retained for RouterInfo verification cannot authorize explicit
routes after its anchor disappears. Java's candidate list selection differs
from the [fixed native peer order](../../../docs/interoperability/tunnels.md).

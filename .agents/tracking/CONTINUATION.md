<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Resume work

Start at [AGENTS.md](../../AGENTS.md). The signed release tag
`v4.2.0` fixes the baseline at `083c2f2357a6ffb9a871787410053f7f80e20a60`.
Current static development starts from main at
`6a67a2fbdb7d25f0aadf25b4a0f148be5dee5824`. Recheck HEAD and the diff.
Post-release recipe changes belong on main.
Earlier Git, lint and CodeQL permissions have expired.

The next review started at local `f22e36ff6`. Preserve the existing
unpublished commits. Read REG-0435 through REG-0438 for the embedded
host, directory lock, transport proxy and netDb decisions.

Keep this series local while CodeQL default setup is configured. Resume
from the [parity handoff](../../docs/parity/CONTINUATION.md) and review
[pending cases](../../docs/ci/PENDING-VALIDATIONS.md) on the selected SHA.

- **FMT-01 and REG-421**. Review the [validation register](PENDING-VALIDATIONS.md)
  before claiming coverage of the reformatted sources. Trace CFG-TRUST
  and CLI-STATUS separately in [TODO](TODO.md).

- **DOC-SPLIT** moves internal histories out of the installation tree.
  Review [public navigation](../../docs/index.md), docs/mkdocs.yml,
  CMake Documentation filters, packaging contracts and the split policy
  checks together. Finish the [pending validations](PENDING-VALIDATIONS.md).
- **REL-420**. See [release evidence](../../docs/releases/4.2.0.md#release-evidence)
  for the exact runs and remaining platform and interoperability limits.
- **Network and clients**. Inspect the latest [progress](PROGRESS.md)
  before changing per-section proxy authentication, SOCKS UDP mapping,
  accepted-stream ownership across reload, or pending LeaseSet lookups.
  Compare both roles using isolated synthetic peers. No mixed-network
  result follows from source review.
- **References**. Java `i2p-2.14.1` at
  `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` is the stable comparison.
  The router openssl review reaches `27b219d8572f67720a93ba56717786ff85773ae9`.
  [Reference sources](../context/REFERENCES.md) distinguish imports,
  experimental Java work and fixture versions.

Choose the next task from [TODO](TODO.md) by [priority](PRIORITIES.md).
Keep this handoff short. Move completed history to the progress log.

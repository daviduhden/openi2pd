<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Resume work

Start at [AGENTS.md](../../AGENTS.md). At the documentation split,
local main was `bbd3d25fd41d04f616defe53c167ef22cb728f48`, 46 commits
ahead of the local origin/main ref. Compare status and diffs again.
Preserve existing uncommitted proxy, tunnel, Streaming, test and policy
changes. This snapshot has no release or validation authority.

- **DOC-SPLIT** moves internal histories out of the installation tree.
  Review [public navigation](../../docs/index.md), docs/mkdocs.yml,
  CMake Documentation filters, packaging contracts and the split policy
  checks together. Finish the [pending validations](PENDING-VALIDATIONS.md).
- **REL-420** is blocked. 4.1.0 remains the published baseline. 4.2.0
  is a source candidate. See [blockers](BLOCKERS.md) before any publication.
- **Network and clients**. Inspect the latest [progress](PROGRESS.md)
  before changing per-section proxy authentication, SOCKS UDP mapping,
  accepted-stream ownership across reload, or pending LeaseSet lookups.
  Compare both roles using isolated synthetic peers. No mixed-network
  result follows from source review.
- **References**. Java `i2p-2.14.1` at
  `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` is the stable comparison.
  The router openssl review reaches `a45a00000d22be160018bb94393f0770a806f09c`.
  [Reference sources](../context/REFERENCES.md) distinguish imports,
  experimental Java work and fixture versions.

Choose the next task from [TODO](TODO.md) by [priority](PRIORITIES.md).
Keep this handoff short. Move completed history to the progress log.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Reference sources

- [Java comparison](../../.agents/audits/feature-parity/reference.md). Inspect both
  upstream tag refs before changing the target. Preserve tag object,
  peeled commit, release date and older fixture provenance separately.
- [Upstream imports](../../docs/upstream-sync.md) and
  [reviewed changes](../audits/upstream-sync.md). Record the range,
  dispositions and affected consumers. A review does not imply a merge.
- [Protocol specifications](../../docs/protocols/README.md) and
  [test fixtures](../../tests/interop/FIXTURES.md). Keep Java checkouts
  external and read-only.
- Version authorities are libi2pd/version.h, privsep/Protocol.h,
  Android Gradle configuration, release tags and published asset digests.
  Confirm remote state with read-only gh before making claims.

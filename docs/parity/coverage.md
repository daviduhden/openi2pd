<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Scope of available evidence

For the six [inventory entries](inventory.md), 6/6 have native regression
fixtures registered in `tests/CMakeLists.txt`. One of the six also has an Android
control test. Only SAM has a two-listener comparison in this change.
None of these counts measures project-wide Java parity.

The [case list](validation.md) separates local policy assertions from
external observations. There are no new execution results for these
changes. A missing listener, disabled torrent build or absent test report
cannot establish a pass. Keep the [mixed-role matrix](../interoperability/test-matrix.md)
separate from native test coverage.

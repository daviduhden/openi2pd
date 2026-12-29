<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Scope of available evidence

For [FEAT-0424 through FEAT-0429](inventory.md), 6/6 have native regression
fixtures registered in `tests/CMakeLists.txt`. One of the six also has an Android
control test. Only SAM has a two-listener comparison in this change.
None of these counts measures project-wide Java parity.

All four additional entries FEAT-0435 through FEAT-0438 have focused
fixtures. Only two involve external protocols. Neither has a new
mixed-router result. Go initialization, local locking and a synthetic
SOCKS reply cannot count as completed Java traffic.

The [case list](validation.md) separates local policy assertions from
external observations. There are no new execution results for these
changes. A missing listener, disabled torrent build or absent test report
cannot establish a pass. Keep the [mixed-role matrix](../interoperability/test-matrix.md)
separate from native test coverage.

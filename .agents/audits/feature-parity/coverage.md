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
external observations and now records every pending VALIDATION ID plus
explicit pending mixed-role, Android device/SAF and native/Java migration
scenarios. The December 30 corrections REG-0453 through REG-0464 add pending
cases VALIDATION-4505 through VALIDATION-4507, alongside VALIDATION-4504 for
Windows optional apps; the independent static audit follow-up REG-0465
through REG-0480 adds VALIDATION-4508, and the mail/IRC modernization pass
REG-0481 through REG-0484 adds VALIDATION-4509. All add prepared checks only.
There are no new execution results for these changes. Checked-in parser
fixtures retain 2.13.0 corpus provenance rather than 2.14.1 target evidence,
and the historical 4.2.0 proxy run is not a current-source pass. A missing
listener, disabled torrent build or absent test report cannot establish a
pass. Keep the [mixed-role matrix](../../../docs/interoperability/test-matrix.md)
separate from native test coverage.

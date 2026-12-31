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
through REG-0480 adds VALIDATION-4508, the mail/IRC modernization pass
REG-0481 through REG-0484 adds VALIDATION-4509, netDb/LeaseSet/I2CP parity
REG-0485 adds VALIDATION-4510, IMAP/OpenPGP packaging adds VALIDATION-4511,
documentation/skills/comment review adds VALIDATION-4512,
TUI/Android redesign corrections REG-0486/REG-0487 add VALIDATION-4513,
branding/design-system/packaging corrections REG-0488 add VALIDATION-4514,
the current dirty-front corrections REG-0489 through REG-0506 add
VALIDATION-4515 through VALIDATION-4528 (Snark helper/harness, SEC-4503 TLS
credential/test, SU3 DSA-SHA1, regression-test namespace fixes, clove/I2NP/
RouterInfo/NetDb parity, AddressBook signed properties, Android internal
data-dir migration, HTTP proxy parity, Linux supervisor namespace/cgroup,
TUI commands/secret history, I2PControl parity, mail zero-byte/empty/wipe/
display, Streaming/Datagram UTF-16 options and docs/skills sync), and the
final delta REG-0507 through REG-0513 adds VALIDATION-4529 through
VALIDATION-4535 (I2PTunnel Java config parity, Windows desktop session
shutdown, static package Recommends, Android inverse-audit port/reseed/
data-dir fixes, RouterInfo diagnostic/NetDb final review, final
mail/Streaming/TUI/I2PControl/docs-skills sweep and final integration scan
fixes for HTTP interop 503 expectations, I2PTunnel compression fixtures
and RouterInfo legacy NTCP2 IPv4 fallback). All add prepared checks
only. The parity register currently holds 153 features, 385 proposal rows
/ 264 unique IDs / 19 batches and 88 test rows; TSV regressions remain
historical through REG-0043 with markdown BUILD-REGRESSIONS holding
REG-0435–REG-0513. There are no new execution
results for these changes; existing run `52887020976` on `ccf8b97d2` is
failure evidence only (Snark static helper dereference and
`test-i2pcontrol-credential.cpp:128` const `X509_NAME` compile, fixed
uncommitted; earlier `52883791508` compile failures fixed by `ccf8b97d2`/
`5009f5ac6`). Checked-in parser fixtures retain 2.13.0 corpus provenance
rather than 2.14.1 target evidence, and the historical 4.2.0 proxy run is
not a current-source pass. A missing listener, disabled torrent build or
absent test report cannot establish a pass. Keep the
[mixed-role matrix](../../../docs/interoperability/test-matrix.md)
separate from native test coverage.

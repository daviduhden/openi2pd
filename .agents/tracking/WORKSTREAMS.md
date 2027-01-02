<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Workstream coverage and dependencies

Use [TASKS](TASKS.md) for the owner, origin, technical state, action and
acceptance criteria of each ID. This view counts memberships in that
register. A work package can concern several areas. Count each ID once
per row. Never add rows to estimate feature coverage. Use the separate
[proposal ledger](../audits/parity/proposals.md), [task history](TODO.md)
and [regression records](../audits/README.md) for finer-grained scope.
All those records remain in force. A membership count says nothing about
the number of tests, platforms or proposals still open in that package.

## Evidence by area

The technical state is the second value in the status field. Pending
includes `NOT_EVALUATED`, `PLANNED` and `APPROVED`. Active means
`IN_PROGRESS`. Reviewed means `STATICALLY_REVIEWED`. Cases means
`TESTS_PREPARED`, regardless of outstanding implementation work. CI
and failed mean `CI_PENDING` and `CI_FAILED` respectively. Every
other column uses the state of the same name. Keep the distinction
between a regression prepared for a specific change and validation of
a subsystem. Superseded and inapplicable entries remain in TASKS with
their reasons and drop out of active membership.

| Area | Work package IDs | Total | Pending | Active | Partial | Implemented | Reviewed | Cases | CI | Failed | Validated | Blocked |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| C++23 | CORE-4501 MEM-4502 PROTO-4510 | 3 | 0 | 0 | 1 | 0 | 0 | 2 | 0 | 0 | 0 | 0 |
| Memory | MEM-4501 MEM-4502 MEM-4503 MEM-4504 | 4 | 0 | 0 | 2 | 0 | 0 | 2 | 0 | 0 | 0 | 0 |
| Concurrency | CONC-4501 CONC-4502 CONC-4503 CONC-4504 CONC-4505 CONC-4506 CONC-4507 CONC-4508 CONC-4509 CONC-4510 | 10 | 0 | 0 | 1 | 0 | 0 | 9 | 0 | 0 | 0 | 0 |
| Security | SEC-4500 SEC-4501 SEC-4502 SEC-4503 SEC-4504 SEC-4505 SEC-4506 STORE-4501 HARDEN-4501 HARDEN-4502 MEM-4504 PORT-4505 AND-4504 SEC-4507 SEC-4508 IPC-4505 AND-4505 HARDEN-4503 | 18 | 0 | 0 | 2 | 0 | 0 | 15 | 0 | 0 | 0 | 1 |
| Privacy | PRIV-4501 PRIV-4502 PRIV-4503 SEC-4503 SEC-4504 SEC-4505 SEC-4507 MAIL-4504 | 8 | 0 | 0 | 2 | 0 | 0 | 6 | 0 | 0 | 0 | 0 |
| Process separation | ARCH-4501 IPC-4501 IPC-4502 PORT-4502 HARDEN-4502 SEC-4507 HARDEN-4503 | 7 | 0 | 0 | 3 | 0 | 0 | 4 | 0 | 0 | 0 | 0 |
| IPC | IPC-4501 IPC-4502 IPC-4503 IPC-4504 IPC-4505 | 5 | 0 | 0 | 1 | 0 | 0 | 4 | 0 | 0 | 0 | 0 |
| Portability | PORT-4501 PORT-4502 PORT-4503 PORT-4504 PORT-4505 HARDEN-4501 HARDEN-4502 BUILD-4501 CI-4502 SEC-4507 HARDEN-4503 | 11 | 0 | 0 | 3 | 0 | 1 | 7 | 0 | 0 | 0 | 0 |
| OpenBSD | PORT-4501 SEC-4500 SVC-4501 HARDEN-4502 SEC-4507 | 5 | 0 | 0 | 3 | 0 | 0 | 2 | 0 | 0 | 0 | 0 |
| Provider integration | CRY-4501 SEC-4501 SEC-4503 CONC-4506 CRY-4502 | 5 | 0 | 0 | 0 | 0 | 0 | 5 | 0 | 0 | 0 | 0 |
| I2P Java | JAVA-4501 APP-4501 SEC-4507 | 3 | 0 | 0 | 3 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| Interoperability | INTEROP-0439 INTEROP-0440 SNARK-4501 SEC-4507 SNARK-4503 CRY-4502 | 6 | 0 | 0 | 2 | 0 | 0 | 4 | 0 | 0 | 0 | 0 |
| Transports | PROTO-4501 PROTO-4502 SEC-4507 PROTO-4511 | 4 | 0 | 0 | 3 | 0 | 0 | 1 | 0 | 0 | 0 | 0 |
| netDb | PROTO-4502 PROTO-4508 PROTO-4509 STORE-4501 SEC-4507 PROTO-4511 STORE-4502 | 7 | 0 | 0 | 2 | 0 | 0 | 5 | 0 | 0 | 0 | 0 |
| Tunnels and I2NP | PROTO-4503 CONC-4505 INTEROP-0440 SEC-4507 PROTO-4511 PROTO-4513 | 6 | 0 | 0 | 2 | 0 | 0 | 4 | 0 | 0 | 0 | 0 |
| Client protocols | PROTO-4504 PROTO-4505 PROTO-4506 PROTO-4507 PROTO-4508 PROTO-4509 PROTO-4510 PRIV-4503 SEC-4505 SEC-4507 SEC-4508 PROTO-4512 PROTO-4513 | 13 | 0 | 0 | 3 | 0 | 0 | 10 | 0 | 0 | 0 | 0 |
| Applications | APP-4501 CONC-4507 PRIV-4502 STORE-4502 | 4 | 0 | 0 | 1 | 0 | 0 | 3 | 0 | 0 | 0 | 0 |
| I2PSnark | FEAT-0441 FEAT-0442 SNARK-4501 SNARK-4502 UP-4501 SEC-4505 SEC-4507 SNARK-4503 | 8 | 0 | 0 | 3 | 0 | 0 | 5 | 0 | 0 | 0 | 0 |
| Mail | MAIL-4501 MAIL-4502 MAIL-4503 PGP-4501 SEC-4505 SEC-4507 MAIL-4504 | 7 | 0 | 0 | 5 | 0 | 0 | 2 | 0 | 0 | 0 | 0 |
| IRC | IRC-4501 IRC-4502 IRC-4503 OTR-4501 SEC-4507 | 5 | 0 | 0 | 4 | 0 | 0 | 1 | 0 | 0 | 0 | 0 |
| OTR | OTR-4501 SEC-4507 | 2 | 0 | 0 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| OpenPGP | PGP-4501 | 1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| TUI | FEAT-0444 FEAT-0445 FEAT-0446 FEAT-0447 SEC-4504 SEC-4507 FEAT-0448 | 7 | 0 | 0 | 2 | 0 | 0 | 5 | 0 | 0 | 0 | 0 |
| Vi and Emacs | FEAT-0444 FEAT-0445 FEAT-0448 | 3 | 0 | 0 | 1 | 0 | 0 | 2 | 0 | 0 | 0 | 0 |
| Android | AND-4501 AND-4502 AND-4504 REG-0443 MAIL-4503 IRC-4503 FEAT-0442 SEC-4507 AND-4505 | 9 | 0 | 0 | 5 | 0 | 0 | 4 | 0 | 0 | 0 | 0 |
| Material 3 Expressive | AND-4502 REG-0443 | 2 | 0 | 0 | 1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 |
| CLI | CLI-4501 FEAT-0446 IPC-4504 SEC-4504 SEC-4507 | 5 | 0 | 0 | 2 | 0 | 0 | 3 | 0 | 0 | 0 | 0 |
| Internationalization | I18N-4501 MAIL-4503 IRC-4503 SEC-4507 | 4 | 0 | 0 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| Branding | BRAND-4501 | 1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| Upstream | UP-4501 STORE-4501 PROTO-4510 SEC-4507 | 4 | 0 | 0 | 2 | 0 | 0 | 2 | 0 | 0 | 0 | 0 |
| Build and dependencies | BUILD-4501 HARDEN-4501 CRY-4501 SEC-4506 SEC-4507 | 5 | 0 | 0 | 3 | 0 | 0 | 2 | 0 | 0 | 0 | 0 |
| Tools | TOOLS-4501 | 1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| Packaging | PKG-4501 SVC-4501 SEC-4506 SEC-4507 | 4 | 0 | 0 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| Services | SVC-4501 SEC-4500 IPC-4501 CONC-4510 SEC-4506 | 5 | 0 | 0 | 3 | 0 | 0 | 2 | 0 | 0 | 0 | 0 |
| Releases | REL-4501 | 1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| Regressions | REG-4501 REG-0443 REG-0448 | 3 | 0 | 0 | 1 | 0 | 0 | 2 | 0 | 0 | 0 | 0 |
| Warnings | REG-4501 BUILD-4501 | 2 | 0 | 0 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| Tests | TEST-4501 INTEROP-0439 INTEROP-0440 SNARK-4501 SEC-4507 SNARK-4503 TEST-4502 | 7 | 0 | 0 | 3 | 0 | 0 | 3 | 0 | 0 | 1 | 0 |
| Manual CI | REG-0448 VALIDATION-4501 CI-4502 SEC-4507 | 4 | 0 | 0 | 2 | 0 | 0 | 2 | 0 | 0 | 0 | 0 |
| Human documentation | DOC-4501 DOC-4502 DOC-4503 DOC-4504 SEC-4507 DOC-4505 | 6 | 0 | 0 | 4 | 0 | 1 | 1 | 0 | 0 | 0 | 0 |
| Instructions and skills | CONT-4500 CONT-4505 CONT-4506 SEC-4507 DOC-4505 AUD-4501 | 6 | 0 | 1 | 3 | 0 | 0 | 2 | 0 | 0 | 0 | 0 |

## Keeping the matrix current

REG-0516 extends the existing CONT-4506 validator cases. Its technical
state remains `TESTS_PREPARED` and its membership is unchanged.

The 4.3.1 maintenance release extends existing `BRAND-4501` (display
name/assets/policy) and `REL-4501` (release/version/notes/workflows) without
adding package IDs, so the matrix membership and counts above remain
unchanged. `BRAND-4501` and `REL-4501` retain technical status `PARTIAL`
because manual visual/PE/device and optional-lane checks remain pending;
`VALIDATION-4538`/`4539`/`4540` validated the published 4.3.1 exact-SHA
campaign and `VALIDATION-4542` validated post-publication
recipe/formula/tap checks on `942358557` and tap commit `4337827`. See
[PENDING-VALIDATIONS](PENDING-VALIDATIONS.md).

Update affected rows when adding a work package or changing its technical
state. Use the work register for assignments, decisions and pending tests.
The manual `perl-agent-workstreams` fixture checks IDs, membership and
arithmetic. It cannot certify implementation or validate a reported result.
Keep external dependencies in [blockers](BLOCKERS.md). A stopped campaign
does not prevent work on unrelated areas.

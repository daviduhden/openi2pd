<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: interoperability test matrix.
-->

# Test matrix

The 4.2.0 Linux dispatch must select `java_mixed_interop=true`.
Keep separate results per OpenSSL major for the mixed router job and
the [tunnel and proxy cases](../../tests/interop/README.md).
The first Java destination marker only permits peer startup. Require
all six end-to-end transfers, twelve specific refusals and the final
success marker. These cases do not cover Java I2PSnark transfer.

Every scenario is prepared for supervisor-approved manual CI. No
execution is implied by this table.

| ID | Emitter | Receiver | Purpose | Prepared evidence |
|---|---|---|---|---|
| INT-001 | Java | Java | Reference behavior | `tests/interop` vectors and mixed scenario |
| INT-002 | native | native | Internal health | Native CTest suites |
| INT-003 | Java | native | Inbound parsing/output | `interop-vectors`, mixed I2CP job |
| INT-004 | native | Java | Outbound wire compatibility | `interop-identity`, mixed I2CP job |
| INT-005 | Java floodfill | native client | LeaseSet lookup/store | Mixed router scenario |
| INT-006 | native floodfill | Java client | LeaseSet serving | Mixed router scenario |
| INT-007 | Java/native peers | mixed path | Multi-hop tunnel transport | Prepared topology scenarios |
| INT-008 | Java I2PSnark | native seeder | Torrent transfer/metadata | Prepared torrent scenarios |
| INT-009 | native I2PSnark | Java leecher | Torrent transfer/comments | Prepared torrent scenarios |
| INT-010 | Android client | desktop Java service | End-to-end mobile service | Device lane pending |

The infrastructure lives under `tests/interop/` with checked-in
fixtures, topology helpers and verdict validators. See
[validation.md](validation.md) and the manual
[validation matrix](../ci/VALIDATION-MATRIX.md).

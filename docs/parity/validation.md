<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Pending checks for the reviewed features

All rows are **AWAITING_SUPERVISOR_APPROVAL**. Record the exact native
revision and [Java commit](reference.md) before any campaign. The native
fixtures belong to the torrent-enabled Linux CTest suite in
`build-linux.yml` with `linux_floor_toolchains` enabled. Android unit coverage belongs to `build-android.yml`.
Enable `java_mixed_interop` for the SAM probe after I2CP delivery.
The other mixed observations require separate supervision and setup.

| Validation | Written fixture | Acceptance evidence |
|---|---|---|
| VALIDATION-0424 | TEST-0424 `test-sam-control-framing` and `tests/interop/sam-version-probe.pl` | Preserve CTest and the probe TSV. Both isolated bridges must independently match each expected reply. |
| VALIDATION-0425 | TEST-0425 `test-netdb-dsrm-correlation` | Preserve queue and cap assertions. Observe the timer and next-reply drains separately with and without tunnels in an isolated topology. |
| VALIDATION-0426 | TEST-0426 `test-torrents-magnet` and `TorrentControlTest` | Preserve CTest and JUnit. Compare decoded topics in both clients, verify cancellation before discovery and cross-import a synthetic magnet in Java. |
| VALIDATION-0427 | TEST-0427 `test-torrents-requests` | Confirm priority before rarity and exhaustion after three leases. Separately measure allocations and selection time against the baseline under matched loads. |
| VALIDATION-0428 | TEST-0428 test-su3-bounds and test-transports-prestart-send | A failed family scan must prevent startup with named families. Verify cold start and disabled restart. |
| VALIDATION-0429 | TEST-0429 tunnelpool reuse, SAM stream and I2CP session lifecycle | Check both path orders, conflicting subsessions and valid retries. |
| VALIDATION-0435 | TEST-0435 Go lock and embedded lifecycle fixtures plus Linux floor plan cgo link | Require both GCC and Clang PIE links, C_RunPeerTest, per-case JSON verdicts and no secret or missing router.info in logs. |
| VALIDATION-0436 | TEST-0436 daemon-recovery.pl and router static-key fixture | Observe contested startup, failed lock rollback, retained ownership through drain and clean reacquisition without damaging existing state. |
| VALIDATION-0437 | TEST-0437 test-ssu2-proxy-lifecycle and test-ssu2-socket-lifecycle | Require both lifecycle fixtures, RouterInfo refresh, controlled proxy refusal, dual-stack handling and no direct packets after disconnect. |
| VALIDATION-0438 | TEST-0438 test-netdb-dsrm-correlation, test-netdb-clove-origin and garlic fixtures | Check referral permissions, recipient garlic envelope selection and direct-garlic sender binding in an isolated topology with and without tunnels. |

See the [campaign matrix](../ci/VALIDATION-MATRIX.md) for wider dependencies and
the [pending rows](../ci/PENDING-VALIDATIONS.md) for current cases.

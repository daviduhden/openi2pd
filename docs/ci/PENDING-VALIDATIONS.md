<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Pending validations

All rows are **AWAITING_SUPERVISOR_APPROVAL**. The latest code
candidate is `eb09d7628256cf69f218ef31e5e14ceb27434c86` on local main.
Select the full published descendant containing the final corrections
and documentation. Apply the [approval prerequisites](SUPERVISOR-APPROVAL.md).
No candidate is approved by this table.

| ID | Priority | Workflow and platform | Required observations |
|---|---|---|---|
| VALIDATION-0428 | P0 | build-linux.yml with linux_floor_toolchains, build-openbsd.yml, build-windows.yml | Build core, API and daemon. Run test-su3-bounds and test-transports-prestart-send. Require fresh unique family anchors, canonical hashes and failure before admission. Record restart and logger cleanup separately. |
| VALIDATION-0429 | P0 | build-linux-openssl3.yml and build-linux-openssl4.yml | Preserve CTest from test-tunnelpool-reuse-policy, test-sam-stream-lifecycle and test-i2cp-session-lifecycle. Reject invalid or conflicting peer options before reservation. Confirm SESSION ADD rejection and retry on the same ID and port, both executor modes and inbound reversal. |
| VALIDATION-0430 | P0 | validation.yml on Linux with perl_style | Require Perl::Critic and Test::More including approval mutations and malformed evidence. Keep findings and exact file inventory. |
| VALIDATION-0424 | P1 | build-linux.yml with java_mixed_interop | Require [HELLO cases](../parity/validation.md) on both OpenSSL branches after I2CP delivery. Preserve SAM TSV, JSON, JUnit, summary and both SHAs. |
| VALIDATION-0425 | P1 | Linux CTest plus isolated floodfill setup | Check DSRM bounds, duplicate policy and both queue drains. Require path observations during tunnel withdrawal. The mixed floodfill driver is still missing. |
| VALIDATION-0426 | P1 | Linux with linux_floor_toolchains and build-android.yml | Run native magnet and Android control tests. Check preview and cancellation on a terminal and a device. No discovery before confirmation. |
| VALIDATION-0427 | P2 | Linux with linux_floor_toolchains | Verify priority and rarity in test-torrents-requests. Compare allocation counts and time under equal peer maps in a separate benchmark. |
| VALIDATION-0431 | P1 | debian-derivatives.yml | Preserve unstable Debian and Devuan resolver logs, build-deps.log, Lintian, package installation and smoke results. Missing ABI packages remain external. |
| VALIDATION-0432 | P1 | validation.yml and crypto-tsan.yml | Keep ASan with leak detection, UBSan and TSan reports separate. Stress concurrent transport timers, selection and failed starts. |
| VALIDATION-0433 | P2 | agent-maintenance.yml and validation.yml | Review navigation, installed links, knowledge tracking and source contracts at the final SHA. |
| VALIDATION-0434 | P2 | Isolated swarm driver pending | TEST-4701 through TEST-4723 in tests/interop/scenarios/snark.tsv require real Java and native peers, verified bytes, negative controls and device evidence for SAF. |

Follow the [validation matrix](VALIDATION-MATRIX.md) from build and basic
checks through core protocols, clients, stability, platforms and mixed roles.
Keep the isolated network disconnected from public I2P. Preserve redacted
logs and per-job verdicts. Treat a prerequisite failure separately from any
test that never ran.

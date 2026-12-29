<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Pending validations

All rows are **AWAITING_SUPERVISOR_APPROVAL**. The source revisions
identify the latest change required by each case at the time of review.
Select the full published descendant containing the final corrections
and documentation. Apply the [approval prerequisites](SUPERVISOR-APPROVAL.md).
No candidate is approved by this table.

| ID | Component | SHA | Workflow | Platform | Priority | Reason and acceptance | Status |
|---|---|---|---|---|---|---|---|
| VALIDATION-0435 | Go and C API | e8a57a1c9 | build-linux.yml with linux_floor_toolchains | Linux GCC 13 and Clang 17 | P0 | Compare both PIE links with REG-0435. Require C_RunPeerTest, the source SHA, complete link logs and one JSON pass per named test. No native exit, diagnostic secret or missing router.info. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-0436 | Directory ownership | e8a57a1c9 | build-linux.yml, build-openbsd.yml, build-windows.yml | Linux, OpenBSD, Windows | P0 | Observe competing opens, unsafe children, failed acquisition rollback and successful reacquisition. Retain daemon-recovery and static-key test outcomes without key files. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-0437 | NTCP2 and SSU2 proxy | 6fc85ece1 | build-linux.yml, build-openbsd.yml, build-windows.yml, validation.yml | IPv4, IPv6, TSan | P0 | Require both SSU2 lifecycle fixtures, RouterInfo refresh, controlled proxy refusal and no direct packets after disconnect. Keep per-family results and sanitizer diagnostics. | AWAITING_SUPERVISOR_APPROVAL |
| VALIDATION-0438 | Referral and envelope | 411b53baa | build-linux-openssl3.yml, build-linux-openssl4.yml, build-openbsd.yml | OpenSSL and LibreSSL | P1 | Keep DSRM correlation and garlic results. Require a separate isolated floodfill comparison with and without tunnels, both roles and key types. Mixed path instrumentation remains pending. | AWAITING_SUPERVISOR_APPROVAL |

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

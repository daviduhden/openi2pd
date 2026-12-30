<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Continuing the feature comparison

## December 30, 2026 static continuation

The Java reference remains `i2p-2.14.1` at
`a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`, annotated tag
`1e85daffd1d5ab4add91a0fc7af30525dcca2808`, cloned read-only outside the
fork for comparison. The latest inspected stable tag is unchanged.

Static review corrected and regression-tested: destination pre-start
listener lifecycle, address-book origin sidecar termination, direct-garlic
netDb sender provenance and go-away RouterInfo replies, SSU2/tunnel CSPRNG
failure paths, TUI per-verb receipt fields, Android autostart independence,
PGP/MIME shared part budget, Perl::Critic expression complexity, Unix port
archives and required test inventories, Windows private-input directory
pinning, log worker dot components and tracker datagram failure accounting.
All cases are listed in
[BUILD-REGRESSIONS](../BUILD-REGRESSIONS.md) REG-0439 through REG-0452 and
in [PENDING-VALIDATIONS](../ci/PENDING-VALIDATIONS.md). The uncommitted
follow-up REG-0449 through REG-0452 adds destination start rollback,
closed tunnel-test/SSU2 flush boundaries, post-parse netDb go-away,
nested-garlic hardening, Windows ancestor/role/LPAC/reparse and Linux
Admin read confinement, OpenBSD imsg local-copy wipe, TUI accepted/error
receipt validation, off-thread Android autostart, 50-torrent tracker
batching, upload queue-full CHOKE, tracker never-announced stats, stable
RPC table/UTF-8 paths and the admin-settings load gate. No `v4.3.0` tag
or release exists; the comparison baseline remains local
`13b3a4b64` plus these uncommitted edits. No build, test, validator,
workflow, device or mixed-peer result exists for these changes; every
pending row remains `AWAITING_SUPERVISOR_APPROVAL`. Publication is still
withheld because GitHub-managed CodeQL default setup remains configured,
per the repository Git policy.

Remaining implementation priorities after this pass: Windows AppContainer
role backends for Network, Crypto and Admin (currently fail closed),
OpenBSD `imsg` production wiring, BOB and SAM UDP-forward hostname
resolution, the remaining Transmission RPC fields, and the existing
mixed-role, Android device, package-install and sanitizer campaigns.

## Continuing the feature comparison

**STATIC_DEVELOPMENT_IN_PROGRESS**. The baseline for this group is
`6a67a2fbd`. The [reference](reference.md) pins Java 2.14.1. Use the
[feature inventory](inventory.md) for scope, [proposals](proposals.md)
for rationale and [dependencies](dependencies.md) before changing any
[implementation](implementation.md).

The next local series starts at `f22e36ff6`. Java remains pinned to
`i2p-2.14.1` at `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`.
Follow [REG-0435 through REG-0438](../BUILD-REGRESSIONS.md) through
`6fc85ece1` for the Go argument boundary, persistent directory lock,
proxy association and floodfill wrapper. Compare both providers and
both traffic directions using the [pending cases](../ci/PENDING-VALIDATIONS.md).
These changes have not been built. The earlier series follows.

The new source covers numeric SAM selection, deferred netDb routing,
legacy torrent topics and new-piece ranking. Read [exceptions](exceptions.md)
and [coverage](coverage.md) before interpreting historical results.
No new run has established runtime behavior. Record the candidate SHA
and supervisor decision for each [validation](validation.md) separately.
Follow [remaining work](remaining-work.md) for mixed-role evidence.

Local implementation commits are 25e8c451 (routing), 29698eec (SAM),
3109ff67 (import), 0d4c1de9 (ranking), bbd3956c4 (CI dependencies),
f4f0a671 (swarm specifications) and 95ec7d97 (Linux gate and reporting).
Publication remains pending while managed scanning can run on push.
Use the [supervisor checklist](../ci/PENDING-VALIDATIONS.md) before
selecting a candidate. The swarm driver and cross-platform recovery
checks remain open.

Trust follow-up includes 1f93f7be (guard fixtures), 27fece02e
(startup), 1966b65c (pool admission), c5bea750 (effective peer options)
and e3432d75 (SAM subsessions). Review 0428 and 0429 before interpreting
any new connectivity failure. A previously tolerated invalid policy may
now prevent startup or session creation.

The code and test revision is `eb09d7628256cf69f218ef31e5e14ceb27434c86`.
The loopback fixture completes HELLO before checking that a rejected
SESSION ADD leaves the port and ID available. Select a published descendant
that includes the tracking updates for future review. Keep both Linux inputs
`linux_floor_toolchains` and `java_mixed_interop` enabled for full coverage
of this group. See the [external requirements](../ci/SUPERVISOR-APPROVAL.md).

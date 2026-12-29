<!-- See the LICENSE file at the top of the project tree for copyright and license details. -->

# Continuing the feature comparison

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

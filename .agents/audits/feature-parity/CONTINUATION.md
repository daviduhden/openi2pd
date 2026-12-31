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
[BUILD-REGRESSIONS](../build-regressions/BUILD-REGRESSIONS.md) REG-0439 through REG-0480 and
in [PENDING-VALIDATIONS](../ci/PENDING-VALIDATIONS.md) as VALIDATION-0424
through VALIDATION-0452, VALIDATION-4501 and VALIDATION-4504 through
VALIDATION-4509. REG-0465 through REG-0480 record the independent static
audit follow-up across torrent RPC/comments/DHT/limits/verification/SAF,
interoperability harness, TUI/i18n, proxy/SAM/SSU2/LeaseSet/NTCP2/OTR,
directory durability, Android UI/a11y, OpenBSD policy and
packaging/Windows/upstream alignment. The uncommitted follow-up REG-0449 through REG-0452 adds
destination start rollback, closed tunnel-test/SSU2 flush boundaries,
post-parse netDb go-away, nested-garlic hardening, Windows
ancestor/role/LPAC/reparse and Linux Admin read confinement, OpenBSD imsg
local-copy wipe, TUI accepted/error receipt validation, off-thread Android
autostart, 50-torrent tracker batching, upload queue-full CHOKE, tracker
never-announced stats, stable RPC table/UTF-8 paths and the admin-settings
load gate. The later static passes add REG-0453 through REG-0455
(compile/warning blockers, POSIX private-directory creation and Android
setup lifecycle, VALIDATION-4505), REG-0456 through REG-0461 (Snark
harness, mail contacts/stage cleanup, torrents RPC precedence, BOB/SAM
resolution lifecycle, IRC/OTR SMP safety and Android/Nix/documentation
precision, VALIDATION-4506), and REG-0462 through REG-0464 (platform
isolation, core security/privacy and hardened packaging/service/example
review, VALIDATION-4507). REG-0481 through REG-0484 record the mail/IRC
modernization pass (VALIDATION-4509); REG-0485 records netDb/LeaseSet/I2CP
parity corrections (VALIDATION-4510); selectable read-only IMAP folder and
opt-in OpenPGP packaging map to VALIDATION-4511; and documentation split,
navigation, skills and comment-only review map to VALIDATION-4512. No
`v4.3.0` tag or release exists; the
comparison baseline remains local `9eea32d8d` (which contains the earlier
`13b3a4b64` work and the local release commits) plus the current
uncommitted edits. No build, test, validator, workflow, device or
mixed-peer result exists for these changes; every pending row remains
`AWAITING_SUPERVISOR_APPROVAL`. CodeQL default setup was disabled on
2026-12-31 (`state=not-configured`) with explicit user authorization, so
automatic push scanning is inactive while workflows remain manual-only;
validation-supervisor protection remains pending. The [parity validation register](validation.md) now lists every
pending VALIDATION ID plus explicit pending mixed-role/migration scenarios
and Android optional-client gaps; checked-in fixtures remain the historical
2.13.0 corpus rather than 2.14.1 target evidence, and the 4.2.0 proxy run
remains historical with the tightened Java `reply=2,4` plus EOF probe still
pending.

A further uncommitted pass on `9eea32d8d` implements asynchronous SAM UDP
forward and BOB hostname resolution with bounded deadlines and I2P-name
refusal, real-state `torrent-get`/`session-get` fields with strict
`torrent-set` rejection, mail contacts/multi-term search/saved-draft and
interrupted-staging recovery, OTRv3 shared-secret SMP, IRCv3
`cap-notify`/`message-tags`, Android Settings autostart recovery and
localized Fastlane metadata, NixOS exit-75 restart/hardening and the Snark
fresh Java receiver harness. NickServ/ChanServ credential commands remain
blocked; no new runtime evidence exists.

Remaining implementation priorities after this pass: Windows AppContainer
role backends for Network, Crypto and Admin (currently fail closed),
OpenBSD `imsg` production wiring, broader Transmission RPC write features
(files/ratios/queues/labels/limits/relocation), and the existing mixed-role,
Android device, package-install and sanitizer campaigns.

## Continuing the feature comparison

**STATIC_DEVELOPMENT_IN_PROGRESS**. The historical baseline for that earlier
group is `6a67a2fbd`. The [reference](reference.md) pins Java 2.14.1. Use the
[feature inventory](inventory.md) for scope, [proposals](proposals.md)
for rationale and [dependencies](dependencies.md) before changing any
[implementation](implementation.md).

The historical local series that follows starts at `f22e36ff6`. Java remains pinned to
`i2p-2.14.1` at `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7`.
Follow [REG-0435 through REG-0438](../build-regressions/BUILD-REGRESSIONS.md) through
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

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Resume work

The December 30 Windows optional-application/portability pass,
release-preparation documentation pass and compile/warning follow-up are
committed locally on top of `d309dd6ef8da1d821c13eb0cacbd357e8b04bb48`
(not pushed) and statically reviewed only (PORT-4504, VALIDATION-4504,
REL-4501). The warning follow-up closed definite compile/link blockers found
statically in Windows optional OpenPGP, test-application-platform,
test-tui-ipc-regression, CredentialStore aliases, POSIX private-directory
fsync and Android SetupFragment lifecycle; fresh CI and optional Windows
client compilation remain pending. Read
`docs/platforms/compatibility.md`, `docs/architecture/platform-capabilities.md`,
`.agents/skills/openi2pd-portability/SKILL.md` and
`.agents/skills/openi2pd-release/SKILL.md`. Windows mail/IRC/OTR adapters
and the bounded eight-client TUI pipe are in the working tree; Windows
OpenPGP currently runs inside standalone mail and still needs a reviewed
helper process for POSIX parity. ReactOS is an explicit experimental
Win32 gate; FreeDOS/remote-only gates fail closed. Release notes
(`RELEASE.md` and `docs/releases/4.3.0.md`), `CHANGELOG.md`, the
release checklist, Android/security/packaging documents and release skills
were aligned with the candidate and its known limits; recipe checksums
that depend on a published 4.3.0 archive remain pinned to verified 4.2.0.
No builds, tests, validators, workflow dispatches, Git writes or releases
were performed for these passes. Push/tag/publication is blocked because
GitHub-managed CodeQL default setup remains configured and automatic on
push, while `validation-supervisor` lacks protection rules and the
repository variables still point to `build-linux.yml` at `d309dd6ef`.
The pending Windows/provider/experimental and release validation cases are
recorded in [PENDING-VALIDATIONS](PENDING-VALIDATIONS.md) and
[BLOCKERS](BLOCKERS.md); preserve every earlier work package and its
validation barrier.

Start at [AGENTS.md](../../AGENTS.md). The December 30 static review
passes add corrections REG-0439 through REG-0452 in
[BUILD-REGRESSIONS](../../docs/BUILD-REGRESSIONS.md) and pending cases
VALIDATION-0439 through VALIDATION-0452 in
[PENDING-VALIDATIONS](../../docs/ci/PENDING-VALIDATIONS.md). The committed
local baseline is `13b3a4b64fe5c8fd0371e110176ba6a8a97d4604`; later
static work (REG-0449 through REG-0452) is uncommitted on top of it. No
`v4.3.0` tag or release exists; the signed release tag `v4.2.0` fixes the
comparison baseline at
`083c2f2357a6ffb9a871787410053f7f80e20a60`. The last inspected
origin/main was `6a67a2fbdb7d25f0aadf25b4a0f148be5dee5824`, 39 commits
behind local main. The worktree still has no dynamic result; CodeQL
default setup remains configured, so publication stays local. Recheck
HEAD and the diff. Post-release recipe changes belong on main.
Earlier Git, lint and CodeQL permissions have expired.

Preserve all unpublished commits and working files. Start with the
[work register](TASKS.md), including dependencies and the current
coordination checkpoint. REG-0435 through REG-0438 cover the embedded
host, directory lock, transport proxy and netDb decisions. Subsequent
work adds SAM streams and mixed exchanges, torrent revision checks and
SAF ownership, the terminal and Android workspaces, supervisor and log
profiles, optional clients and a separate workflow approval job.
Review each consumer before replacing any partially integrated file.
Recover the current assignments from [TASKS](TASKS.md). MEM-4503 covers
publication settings, invalid input and access controls before creation or
reuse. Review CONC-4506 against the acknowledgment paths. Follow IRC-4503
through Android route tickets, isolated session, view protection, APK
exports and named application reports. The UI, service, transfer and
synthetic fixtures are connected. Independent review tightened whole-line
acknowledgments, pending input, target and text checks. PROTO-4508 shares
blinded refresh policy across Destination, Streaming and Datagram. Inspect
the signed UTC day and the last FIN authority before changing the cache.
SNARK-4501 pairs the manual Linux job with the swarm fixture.
UP-4501 traces partial pieces and storage errors to the December snapshot.
Follow STORE-4501 through directory traversal, RI retries, profile reload and
PRIV-4502 through subscription publication, inactive origin grants and
restart. CONC-4507 covers outstanding waits and detached downloads.
Keep PROTO-4509 request dates consistent across the external callers.
CONC-4508 separates individual cancellation from group withdrawal.
Inspect shared waiters, stopped lookups and UTC ambiguity. PRIV-4503
checks the scope and lifetime of authenticated I2CP type 42 updates.
Trace the record authority through renewal, cache hits, retained
streams and datagram sessions. Reimport needs fresh verification even
when the signed publication is unchanged. STORE-4501
class 15 reserves `PP00` for a confirmed absent profile. Inspect both
the worker and the profile reader before altering the receipt. Update
[workstream membership](WORKSTREAMS.md) with technical states (CONT-4506).
PROTO-4510 covers missing data after SYN, 32-bit sequence handling,
monotonic ACK credit and cancellation. Review both timer and direct ACKs.
For PGP-4501 follow `mail/Smtp.h` through `PgpMime.h`, `OpenPgpWorker.*`
and `GpgmeProvider.cpp`. Keep the provider opt-in. The helper must start
before input or account secrets. Trace the terminal and Linux floor job
through to the unprivileged provider fixtures. Check the separate Debian
profile against both supported GPGME branches and the package matrix.
SVC-4501 and PKG-4501 include opt-in client builds and log migration.
PORT-4502/4503 are experimental source ports. Keep the opt-in CMake
gate, peer credential tests, role admission and distribution status in
sync. Verify FreeBSD descriptor rights and persistent message credentials
separately from local TUI pathname credentials on all three systems.
CI-4502 covers disposable identities and a required named test set.
Follow CONC-4509 across failed initial configure and restart. MEM-4504
checks admission before data cleanup and keeps tunnel scan bytes bounded.
Startup and reload now stage one input per selected file through
`TunnelConfigInput.h`. Check the 256-file and 4 MiB budgets, including
filter growth, against the new `test-tunnel-config-input`. Revisit
`test-tunnel-storage-scan` and key/cache semantics after reader changes.
CI-4502 and the new SVC-4501 templates have independent source reviews
and need real guest and service checks. Follow HARDEN-4501 through the
linked Linux ELF images and TEST-4501 through the exact seven or eight
group-cleared cases. Check CRY-4501 from provider initialization to the
per-call context, early returns and fixed array guards in both transports.
Trace retry ownership in `RouterContext.cpp` through the fixed record tests.
Review `mail/StoreDrafts.h` against explicit Unix saves and locked restores
in MAIL-4502. This file format has no automatic migration or send authority.
Check MEM-4504 torrent activation rollback and duplicate RPC paths before
changing shared destination retention.
Trace CONC-4510 from an admitted stop request to the Windows host loop.
CORE-4501 shares `libi2pd/Decimal.h` among local profiles, routes, IPC
and the Windows idle-child fixture. Preserve canonical versus editable
number spellings and the production worker argument shape.
The desktop and installer review found this gap after the language and
branding changes. The new IRC-4501 regression concerns split replies,
005 changes and restaging a roster. All three groups need
actual kernel and service evidence. Follow MEM-4501 through the pooled
RouterInfo constructor, artifact loader, JNI snapshot, signed fixtures
and TOOLS-4501. Check for an available independent verdict before relying
on a named reviewer. The assignments are in TASKS.
Optional clients use `applications/RouteGuard.*`. Review a new route
before and after loopback connect. The listener generation is valid
only on the checked connection. Keep `irc/Otr.cpp` out of the router.
See IPC-4501 through IPC-4503 for service and listener lifetimes.
IPC-4504 separates frame delivery from applied writes. Keep the
administrative code and tunnel receipts in sync across the terminal,
JNI and Android readers. Return to FEAT-0446 for complete target review.
For CLI-4501 follow `ConsoleOptions` through the local TUI channel
and `ConsoleReport.h`. SEC-4501 covers private destination key inputs
and the distinction between refusal and first use. Check private class 25,
create-only publication and the span adapter in MEM-4502 together. Follow
CONC-4502 through idle resume, key replacement and the registry. For
CONC-4503 inspect `LeaseSetRefresh.h`, `GarlicRoutingPath` and all
three consumers. Each can drop a path independently. A stopped
destination can refuse a lookup synchronously. CONC-4504 consolidates
delayed ratchet replies, blinded refresh and datagram retirement.
CONC-4505 ties both reply-key submitters to the running publication
or router service. Keep refusal synchronous. Never count local
admission failure as evidence against a remote router.
Follow PROTO-4505 through both halves of `UDPTunnel.cpp` and the
destination registration gate. Check the per-message protocol and
local admission result separately from remote acknowledgments.
Review PROTO-4506 in `I2CP.cpp`, PROTO-4507 in `SOCKS.cpp` and `SAM.cpp`
and SNARK-4502 in `TorrentsDHT.cpp` and `TorrentsTunnel.cpp` together
with `DatagramDelivery`. An absent cancellation owner means revocation
when a caller supplied a grant. A default send has no such condition.
For PROTO-4502 compare `I2NPProtocol` ingress with `NetDb` role, peer
and reply policy. Keep DSRMs distinct from tunnel replies. See
PROTO-4504 for Streaming verifier order and INTEROP-0439 for mixed peers.
Resume the optional Unix clients at MAIL-4501/4502 and IRC-4501/4502.
Read `mail/AppWorker.h` and `irc/Runtime.cpp` alongside their terminal
consumers. The two interfaces share local route checks, but they have
separate policies for drafts, attachments, queries and profile storage.
Preserve the distinction between `client` and `ircclient` when editing
the examples and the checker. The unfiltered example on port 6668
does not satisfy an IRC ticket.
The Unix IMAP reader uses its own `client` route at 7661, without
external mode. `I2PD_APPLICATIONS_REQUIRED` in `build/CMakeLists.txt`
guards explicit package selections. Include the matching manual.
MAIL-4503 connects the Android workspace to opt-in listeners.
Retain an explicit setup step and protect user-managed files.

Fold-aware navigation uses AndroidX Window 1.5.1. Resume at
`UiWindowLayout`, `UiPanes` and the posture test. A payload selection
now carries five strings and must call `prepareSafMappingChange` while
holding the original mapping ticket. Follow recheck and pause through
the native disk job. The daemon checks direct log admission before
loading an identity. Inspect the new alias refusal in
`tests/daemon-recovery.pl` and the redaction boundary on both worker
platforms. The Windows workflow accepts a source SHA, not a tag name.
See the [approval contract](../../docs/ci/SUPERVISOR-APPROVAL.md) before
assessing manual evidence.

Keep this series local while CodeQL default setup is configured. Resume
from the [parity handoff](../../docs/parity/CONTINUATION.md) and review
[pending cases](../../docs/ci/PENDING-VALIDATIONS.md) on the selected SHA.

- **FMT-01 and REG-421**. Review the [validation register](PENDING-VALIDATIONS.md)
  before claiming coverage of the reformatted sources. Trace CFG-TRUST
  and CLI-STATUS separately in [TODO](TODO.md).

- **DOC-SPLIT** moves internal histories out of the installation tree.
  Review [public navigation](../../docs/index.md), docs/mkdocs.yml,
  CMake Documentation filters, packaging contracts and the split policy
  checks together. Finish the [pending validations](PENDING-VALIDATIONS.md).
- **REL-420**. See [release evidence](../../docs/releases/4.2.0.md#release-evidence)
  for the exact runs and remaining platform and interoperability limits.
- **Network and clients**. Inspect the latest [progress](PROGRESS.md)
  before changing per-section proxy authentication, SOCKS UDP mapping,
  accepted-stream ownership across reload, or pending LeaseSet lookups.
  Compare both roles using isolated synthetic peers. No mixed-network
  result follows from source review.
- **References**. Java `i2p-2.14.1` at
  `a1c317c73c9cbd0b25c210dd5bd7b6baa71197c7` is the stable comparison.
  The router openssl review reaches `27b219d8572f67720a93ba56717786ff85773ae9`.
  [Reference sources](../context/REFERENCES.md) distinguish imports,
  experimental Java work and fixture versions.

Check [TODO](TODO.md) and [priority](PRIORITIES.md) for individual IDs.
Keep this handoff short. Move completed history to the progress log.

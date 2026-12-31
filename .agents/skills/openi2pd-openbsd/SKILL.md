---
name: openi2pd-openbsd
description: Use when changing openi2pd OpenBSD pledge/unveil policy, LibreSSL compatibility, imsg transport, rc.d service files, storage-supervisor startup or OpenBSD transport behavior.
---

## Maintenance & Continuous Learning

When this skill guides a repository change, review it after implementation. Update procedures, tools, configurations, assumptions, examples and validation steps when they changed or when reusable knowledge improves future work; correct inaccurate guidance and omit one-off execution details. Report synchronization in the task summary. Follow the normative process and Definition of Done in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance).
<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd OpenBSD

## Activate when

Use this skill for OpenBSD-specific sandboxing, service integration, LibreSSL
build behavior, imsg adapters, storage-supervisor startup, SSU2/MTU behavior or
an OpenBSD-only regression. Combine it with `openi2pd-privsep` for the
transport-neutral worker contract and `openi2pd-build` for dependency checks.

Read [`../../../AGENTS.md`](../../../AGENTS.md) first. OpenBSD is first-class;
never weaken `pledge`/`unveil` or LibreSSL support to make another platform
pass.

## Inspect first

- `daemon/UnixDaemon.cpp` and `daemon/i2pd.cpp` startup/pledge order.
- `privsep/OpenBSDSandbox.*`, `OpenBSDImsg.*`, `Supervisor.*`, `Worker.*`,
  `RunWorker.*`, `RouterStorage.*`, `TorrentStorage.*`.
- `libi2pd/SSU2*`, `Transports.*`, `RouterInfo.*` for MTU/IPv6/reachability.
- `contrib/openbsd/i2pd.rc`, `i2pd.login`, `i2pd.conf`, `README.md` and the
  `port/` merge template (`Makefile`, `PLIST`, `pkg/README`). The template is
  not selected by CMake and is built only in an external ports tree.
- [`../../../docs/security/openbsd-validation.md`](../../../docs/security/openbsd-validation.md)
  and [`../../../docs/security/privilege-separation.md`](../../../docs/security/privilege-separation.md).

## Reference sources

- [`../../../docs/security/openbsd-validation.md`](../../../docs/security/openbsd-validation.md)
  — package/rc.d, lifecycle, sandbox, TUI/log worker, SSU2 and evidence checklist.
- [`../../../docs/torrent/storage-worker.md`](../../../docs/torrent/storage-worker.md)
  — OpenBSD storage-supervisor bootstrap, fd4 root and socket-only handoff.
- [`../../../docs/security/privilege-separation.md`](../../../docs/security/privilege-separation.md)
  — OpenBSD supervisor/log policy and the broader capability matrix.
- [`../../../contrib/openbsd/README.md`](../../../contrib/openbsd/README.md) —
  native service layout.
- [`../../../docs/dependencies.md`](../../../docs/dependencies.md) — LibreSSL
  floor and OpenBSD notes.
- [`references/openbsd-policy.md`](references/openbsd-policy.md) — policy and
  validation map.

## Reconnaissance

Apply [the preflight](../../../AGENTS.md#permanent-autonomous-development-policy)
and [coordination rules](../../workflows/SUBAGENT-COORDINATION.md).
Use several read-only specialists. Local compiler `-fsyntax-only` is prohibited.
Ask for:

1. when `pledge`/`unveil` is installed relative to worker spawn and config;
2. every inherited fd and descriptor handoff;
3. which paths are unveiled and whether the configured datadir/socket is
   included;
4. the LibreSSL/no-PQ code path and provider capability check;
5. existing OpenBSD-only tests and the workflow job that runs them.

## Parallel implementation

- Keep OpenBSD policy changes separate from generic worker protocol changes.
- Do not edit `daemon/UnixDaemon.cpp` concurrently with another platform agent;
  coordinate shared startup code.
- `contrib/openbsd/` and OpenBSD-only tests can proceed independently from
  Linux/Windows backends.
- The coordinator reviews any change to the supervisor bootstrap or fd4 root
  contract.

## Conventions

- Create and configure every worker while the core is unpledged, then
  install a first pledge with `unveil` and drop it at runtime. No policy
  ever contains `exec` or `error`; retain `proc` only for bounded
  supervisor/verifier reaping/signalling.
- Isolated logging requires `log = file` or `log = syslog`; worker stdio is
  pinned to `/dev/null`, so reject a foreground/stdout sink at startup, worker
  configuration and policy construction instead of silently dropping records.
  Reserve promotion honors the computed backoff, publishes generation state
  and calls `NoteReady` before stability accounting. Install
  `ForbidProcessCreation()` only with an active runtime pledge/unveil sandbox,
  and treat a set barrier as terminal in the supervisor restart monitor.
- The supervisor creates one active and one reserve log worker before its
  `stdio proc` pledge and promotes the reserve without executing. The
  on-demand storage broker stays disabled. Reserve one detached storage
  process for each configured root occurrence before the creation gate.
  Verify worker-owned fd4, matching canonical path and directory identity,
  a successful sandbox ACK before publication, and a fresh Ping/Pong when
  the channel is taken. A claim consumes the slot even if liveness fails.
- Never send a directory descriptor with `SCM_RIGHTS` after `pledge`;
  `sendfd`/`recvfd` prohibit it. Return only the UNIX socket.
- Add `recvfd` only where required for the returned socket; do not add
  `proc` to the core runtime policy without a demonstrated need.
- Use `O_NOFOLLOW`, ownership/device/inode checks and relative `openat` for
  storage bootstrap.
- Keep the OpenBSD rc.d script usable with a non-default user/datadir and
  preserve foreground/runtime semantics.
- Gate post-quantum advertisement on LibreSSL capability; do not advertise an
  unsupported type.

## Known issues and decisions

- Protocol v7 adds the Unix fixed router-file read family
  (`RouterStorageReadRequest` 46 / `RouterStorageReadReply` 47): fixed file
  IDs 1..4, length query with limit 0 or 1..32768 bytes, generation/file-id
  echo, no descriptors, worker-side no-follow regular/single-link/owner/size
  validation and buffer scrubbing. OpenBSD still cannot respawn an exec'ed
  data or router-storage worker after the runtime pledge, so a lost worker
  remains terminal until daemon restart; never promise post-pledge respawn.
  A configured router-storage or router-signer reader must be installed
  before `RouterContext` initialization or startup fails closed.
- I2PControl delegated credentials use `StorageArtifact::I2PControlCredential`
  kind 14 (`i2pcontrol.passwd`, <=1024 bytes) and private input class 21.
  The data worker synthesizes the `I2P0` absence marker only for ENOENT at
  the fixed leaf and rejects an existing file containing that marker; the
  delegated read buffer is cleansed. Malformed/refused artifacts fail startup
  and ambiguous password replacement locks changes.
- The VM's credential tests use a dedicated non-root account with
  the base system's `/var/empty` as its configured home. Assert
  directory existence and lack of write access as that account.
  Tests and JUnit output live in a separate private staging directory.
  The non-root path asserts refusal when supplementary groups remain.
  A root-started fixture in a root-owned stage explicitly seeds a group
  in its child before exercising the production drop. Inspect both
  JUnit files because a passing account-resolution suite alone cannot
  establish a successful transition from root.
- Gate the OpenBSD platform and credential steps on their actual build
  and account prerequisites. Keep the two credential cases independent
  of the broad suite and of each other. Each step returns its own status
  through the failure-copyback shell and each suite retains separate
  JUnit evidence.
- UDPTunnel's shared socket-buffer request is 2 MiB on OpenBSD, matching
  default SB_MAX, and 4 MiB elsewhere. Client startup and UDPSession both
  use it; retain configuration errors if a custom kernel limit still fails.
  The rollback fixture witnesses its checkpoint before classifying an
  injected failure and reports only closed labels/numeric error codes.
  TF-110's exact runner exception remains pending improved CI evidence.


- The imsg write loop attempts nonblocking output before polling and checks
  its original deadline after any partial progress. Timeout or ambiguous
  write/poll failure closes the composed queue instead of replaying a frame.
  Keep zero-budget idle sends distinct from Linux record-queue regressions;
  the imsg correction still needs its own OpenBSD execution evidence.
- `ImsgChannel::AdoptValidated()` installs `Endpoint` enforcement on the
  adopted channel and validates the outer imsg type/ID even on the
  recoverable malformed-payload refusal path; `ImsgChannel` tests expect
  `TooLarge` for an oversized Ping and the CMake `I2PD_HAVE_IMSGBUF_GET=1`
  definition is public so the adapter and test compile the same accessor.
  Preopened storage-root/descriptor checks reject `O_PATH` and non-read-only
  directories.
- The maintained port template delegates sample installation to
  `contrib/openbsd/port/install-examples.sh`, merged beside the external
  Makefile and invoked through `${.CURDIR}`. Do not require a new helper in
  an older release distfile merely to refactor the port's own recipe.
  Preserve the external port directory for pkg data and pass `INSTALL_*`
  macros as actual argv. The helper consumes the already substituted rc.d
  source; it must not bypass ports staging or add a second service authority.
- Audit the shared launcher together with its callers: OpenBSD worker exec
  occurs before the first sandbox, while `ForbidProcessCreation()` fences
  later launches. Do not describe that startup as execution under an x-only
  unveil rule. Review both daemon pledge calls and the policy applier;
  checking only the worker policy misses the core's generated strings.
- The external port template currently has no `patches/` directory. For a
  review patch, retain the base revision and generate `Index:` sections with
  `diff -u -p`; do not install a duplicate patch into the template when the
  in-tree sources already contain the change.
- `BuildOpenBSDPolicy` and `ApplyOpenBSDPolicy` refuse an unveil root of
  `/`, `//` or `///`; a hand-assembled policy is re-checked. An unknown
  pledge token is rejected by `IsKnownPledgePromiseName()` before `pledge(2)`
  can abort a worker. The exhaustive role × unveil regression covers every
  generated rule (RT-026).
- `imsg_free` descriptor ownership and `recvfd` when a control buffer is
  merely offered are unproven; confirm from the OpenBSD 8.0 tree before
  changing the adapter or the storage receive path.

- Profile staging cleanup must not probe arbitrary PIDs after runtime pledge
  drops `proc`. Process-local mutexes do not prove cross-process data-directory
  ownership; preserve unknown staging files instead of deleting a live writer's
  temporary file. CONC-010 leaves crash leftovers pending. See
  [pledge(2)](https://man.openbsd.org/pledge.2).

- `contrib/openbsd/port/` is an external merge template, not selected by CMake
  and not a validated package. `pkg_create`, `pkg_add` and `rcctl` runs remain
  pending.
- Preserve pledge/unveil ordering, fd4 root handoff, post-pledge `sendfd`/
  `recvfd` restrictions and LibreSSL 4.0+/OpenSSL 4.x compatibility.
- The OpenBSD linker warning for `strcat()` originates in Boost.Asio's
  inline `socket_ops::inet_ntop` formatter. Avoid instantiating Asio
  address/endpoint formatting on POSIX; use `FormatAddress`/`FormatEndpoint`
  and the typed `LogPrint` overloads. Check canonical address comparisons
  and persisted keys as well as logging. Inspect successful link steps
  because this diagnostic survives strict compiler warnings. Reject an
  empty formatted key. Never suppress the warning or patch installed Boost.
- Unsupported sandbox paths must return CTest SKIP (77), never a false pass.
- OpenBSD compilation, service lifecycle, TUI and storage-broker runtime
  evidence remain pending manual CI.

- Verify the final log worker under `stdio` for both an inherited append
  descriptor and syslog. Check `sendsyslog` and timezone setup on the
  actual base system. Do not retain `unix` for a preconfigured file.
  Keep the imsg adapter's bounded queue checks distinct from production
  `SOCK_SEQPACKET` traffic. Follow the actual root components on receipt.
  Validate the outer type and ID as well as the decoded request. A
  failed write retires the channel and pending descriptors. Before using
  libutil in a new process, establish a SIGPIPE policy and exercise a
  disconnected peer. Do not rely on MSG_NOSIGNAL inside libutil.
- No policy may name `exec` or `error`. The supervisor pledges `stdio proc`;
  its active and reserve log workers are created and configured before the
  policy and the reserve is promoted without spawning. The on-demand storage
  broker is disabled. A missing or exhausted reservation fails closed.
  Exercise replacement, inode mismatch and exhaustion in the manual
  workflow's unprivileged account. The root suite skips this worker case.
  `OPENBSD_PLEDGE_EXECPROMISES` remains `nullptr`; never pass execpromises and
  never assume pledge/unveil survive `execve`.
- The first pledge is installed after every worker exists and adds `unveil`;
  it must include `recvfd`/`proc` where used because pledge only removes
  promises. The runtime set is a strict subset and drops `unveil`.
  `openbsd.pledge_file` is a true runtime subset: reject empty selections,
  comments/blank lines, tokens outside the base, forbidden runtime promises,
  and selections missing the configured required floor (stdio/rpath/wpath/
  cpath/fattr plus configured `recvfd`/`proc`/`mcast`). `proc` is accepted
  only when the runtime base already has it for log-supervisor or
  reseed-verifier reaping. `unveil_file` entries must be absolute and not `/`.
- Worker identity: bounded `privsep.user`/`privsep.group` resolution before the
  sandbox, uid 0 rejected, setgroups/setgid/setuid and verification in the
  forked child, 25-byte role/nonce/uid/gid hello on fd 5. Descriptors 3/4/5,
  stdio `/dev/null`, >=6 closed; fd4 closed when the role has no root. Never
  resolve the executable through `$PATH` or `/proc`.
- A root core with isolation and no `privsep.user` must fail startup; a
  delegated root must be owned by the worker uid. Workers accept uid 0 only as
  the delegating spawner. The core itself is not dropped.
- Remaining: broker respawn for router/data, and TUI/I2PControl sockets inside
  a storage-unveiled datadir are still a named-socket isolation gap.

- OpenBSD `imsg_get_fd()` detaches a descriptor from the imsg buffer and
  `imsg_free()`/`ibuf_free()` closes any remaining descriptor. Adopt this
  ownership in `OpenBSDImsg` and reject non-AF_UNIX, listening, queued and
  policy-forbidden descriptors. Keep OpenBSD worker spawns before the
  one-way creation barrier and never assume pledge/unveil survives execve.

- Before installing a pathname-based unveil for an inherited storage root,
  call `VerifyOpenBSDStorageRootPath()` (same owned, non-group/world-writable
  directory, no final symlink, matching dev/inode/mode); diagnostics must not
  disclose the path. OpenBSD has no pidfd here: when `waitpid` returns ECHILD,
  retain lost wait authority without numeric signalling or claiming a reap.
- OpenBSD `stdio` permits `sendmsg(2)`/`recvmsg(2)` on an already connected
  inherited channel when no address or SCM_RIGHTS is supplied (the kernel
  maps `SYS_sendmsg`/`SYS_recvmsg` to `PLEDGE_STDIO`); it also provides
  `socketpair(2)`. Do NOT add `unix` to Supervisor/Log/Storage/Crypto/Admin
  roles that create no sockets: `unix` would authorize new AF_UNIX
  socket/bind/connect operations. Only Network keeps `unix` and optional
  `recvfd`; no role grants `sendfd`. The `imsg` adapter enables fd passing
  unconditionally and is documented/tested separately as requiring
  `recvfd sendfd`; production worker channels remain `SOCK_SEQPACKET`.
  `TestPolicySeparation`/`ExpectRoleChannelIO` prove sendmsg/recvmsg under
  the minimal promise set. Keep pre-opened descriptor checks rejecting
  `O_PATH` and missing `FD_CLOEXEC`.

## Do not

- Do not compile, configure, build, run CTest, `systemd-analyze`, rc.d,
  packages, project scripts, validators or compiler `-fsyntax-only` locally.
  Prepare compile-free checks for manual-only CI and use only static source
  inspection and read-only Git checks locally.
- Do not add promises or unveiled paths merely to silence a failure.
- Do not replace a failed sandbox with an unsandboxed fallback.
- Do not claim OpenBSD runtime validation without the manual VM/CI evidence.
- Follow the coordinator-only Git, worktree, commit, push and release rules owned by [AGENTS.md](../../../AGENTS.md#hard-rules). Preserve LICENSE/NOTICE/provenance and technical identifiers/paths unless an approved migration exists. Inspect `git status`/`git diff` before editing.

## Prepare for CI

- Update `test-privsep-openbsd-policy`, `test-privsep-openbsd-imsg`,
  `test-torrent-storage-openbsd` and any transport tests.
- Label platform tests `ipc;security;platform`; they register only on OpenBSD.
  OpenBSD raises small `listen(2)` backlogs to `sominconn` (80) and accepts
  up to three times the queue limit, so backlog-saturation fixtures need a
  raised soft descriptor limit and enough client sockets for that floor, and
  must unlink their scratch socket before a failed assertion can mask the
  original reason in directory cleanup. Asynchronous EOF after closing a
  local client may need an io_context pump with a bounded deadline before
  asserting the server observed teardown.
- Keep `build-openbsd.yml` manual; do not edit its trigger.
- Prepare the validation checklist: build, full CTest, service lifecycle,
  pidfile, sandbox paths, TUI/log worker, signals/shutdown, SSU2/MTU and
  evidence retention.
- Record LibreSSL/no-PQ and OpenBSD runtime checks as pending until the manual
  job actually passes.

- OpenBSD 7.7–7.9 expose `imsg_get()`; 8.0 replaced it with `imsgbuf_get()`
  (1/0/-1 instead of a total size). `build/CMakeLists.txt` probes
  `imsgbuf_get` against `libutil` and defines `I2PD_HAVE_IMSGBUF_GET` as a
  public definition on `i2pd_privsep`; keep the fallback compiling on the
  documented 7.7 floor rather than raising it. `Channel::AdoptValidated`
  proves connected AF_UNIX peers on platforms without usable
  `SO_ACCEPTCONN` instead of rejecting every descriptor on `ENOPROTOOPT`.

## Tracking

Use `OBSD`/I and `OPENBSD-SBX-*`/`PRIVSEP-*`. Record policy before/after,
unveiled paths, inherited fds, tests and the OpenBSD CI/VM lane. Follow the coordinator-owned tracking rules and status vocabulary in [AGENTS.md](../../../AGENTS.md#continuous-agent--skills-maintenance); subagents report proposed rows to the coordinator.

## References

- [OpenBSD policy map](references/openbsd-policy.md)
- [OpenBSD validation checklist](../../../docs/security/openbsd-validation.md)
- [Privilege-separation architecture](../../../docs/security/privilege-separation.md)
- [Global policy](../../../AGENTS.md)

Require the relative field of ConfigureTorrentStorageSupervised to equal
a single dot. Any other path would change the delegated root.

When registering a worker fixture that returns 77 for root, include
its executable in both the credential staging loop and the JUnit
presence check. In particular test-router-storage exercises signed SU3
extraction on OpenBSD. It does not exercise Linux storage in that VM.

For a slot status change, inspect the replacement-root denial, last
successful adoption, exhausted claim and post-clear map in
test-torrent-storage-openbsd. A consumed slot stays spent even if
the worker fails the adoption ping. Never probe a worker from the TUI.

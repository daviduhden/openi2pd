<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

OpenI2Pd: openbsd validation.

Documents project documentation.

-->

# OpenBSD dynamic validation checklist

**Status: reusable checklist with automated release CI evidence.** The manual
OpenBSD 8.0 workflow passed on the published 4.3.1 release commit
`ee73c813d375ebc586ac343dd6498cc00b90d658` (run `53280301470`), including the
300-second slow-host maintenance-fixture budget. The historical 4.3.0 release
commit `089cd1795af0a3ed90bff25fcda3a1b0bda32d08` passed in run `53074699610`,
and the historical 4.1.0 run `51190985222` on
`ebc9f39c1506e5052de67c0719190cdfd6dcc0fa` recorded Clang and LibreSSL build,
full CTest, unprivileged credential checks, privileged drop check, POSIX Make
front end and staged install/port checks. The commands below
remain a reusable operator checklist, not a claim that every optional runtime
scenario or hardware environment was executed; record the OpenBSD release,
package revision, probe output and logs with every run. Results from another
revision do not validate a different tree.

The checklist targets the packaged service (`net/i2pd`) using
`contrib/openbsd/i2pd.rc` and `i2pd.login`, as `_i2pd`, with
`/var/i2pd` as the data directory. Run the privileged commands as root on a
disposable host or VM with no production router identity.

## 1. Package and rc.d identity

```sh
getcap -f /etc/login.conf.d/i2pd i2pd
rcctl getdef i2pd
rcctl get i2pd
ls -ld /etc/i2pd /var/i2pd /usr/local/share/i2pd/certificates
ls -l /var/i2pd/i2pd.pid /var/i2pd/i2pd-tui.sock
```

- Confirm the rendered `/etc/rc.d/i2pd` matches the canonical template after
  the ports framework has substituted `TRUEPREFIX`, `LOCALSTATEDIR` and
  `SYSCONFDIR`; the installed file is not byte-identical to the template.
- Confirm `getcap -f /etc/login.conf.d/i2pd i2pd` reports `i2pd`, not the
  fallback `daemon` class, and that `_i2pd` uses it. If `/etc/login.conf.db` exists, confirm it was rebuilt
  after installing `login.conf.d/i2pd`.
- Confirm `/etc/i2pd` is root-owned/not writable by `_i2pd` and `/var/i2pd`
  is owned by `_i2pd` with no group/world write access.
- Confirm the rendered rc.d sets `pexp="${TRUEPREFIX}/bin/i2pd"`, so
  `rcctl check` matches the binary rather than a stale command line.
- Confirm the package sampled `/var/i2pd/subscriptions.txt` and that it is
  writable by `_i2pd`; the daemon updates it in place.
- Confirm `/var/i2pd/certificates` is not a leftover real directory competing
  with the packaged `/usr/local/share/i2pd/certificates` tree.
- Confirm `/usr/local/share/doc/i2pd` contains `LICENSE`, `NOTICE`,
  `LICENSE.i2pd-tools`; the BSD-3-Clause SPDX declarations on the project
  documents are retained without a standalone notice file.

## 2. Service lifecycle

```sh
rcctl -d enable i2pd
rcctl -d start i2pd
rcctl check i2pd
ps -o pid,user,state,pledge,command -p "$(cat /var/i2pd/i2pd.pid)"
fstat -p "$(cat /var/i2pd/i2pd.pid)"
tail -n 50 /var/log/daemon
```

- The packaged rc.d script runs `--foreground` under `rc_bg=YES`; `rcctl start`
  therefore confirms that rc.subr started the supervised process, not that the
  router finished initializing. For a manual `--daemon` start, the parent waits
  up to 5 minutes for the child readiness byte. In daemon mode success means the
  pidfile was locked, pledge/unveil were applied, the logger started and
  `Daemon_Singleton::start()` returned true. Confirm
  the pidfile and TUI socket are present immediately after `rcctl check i2pd`.
- The rc.d path has no readiness pipe: `rcctl start` cannot report a later
  child failure. Prove the failure reporting with a separate manual
  `i2pd --daemon` probe instead: the parent must wait for the readiness byte,
  return nonzero on failure/timeout and print the error; a timed-out child is
  killed with `SIGKILL`, and no stray `i2pd` process may remain. Do not apply
  that expectation to `rcctl start`.
- The process state from `ps -o state` must include `p` (pledged) and `U`
  (unveil locked); the `pledge` column must list the runtime promises. It must
  never contain `exec`; `proc` may appear only when `privsep.log` or
  `privsep.reseedverifier` needs bounded child reaping/signalling.
- `fstat -p` should show the pidfile descriptor, the TUI listening socket, and
  a `/dev/log` descriptor when `log = syslog` (or otherwise confirm delivery in
  `/var/log/daemon`).
- `rcctl stop i2pd` sends `SIGINT` (the template sets `rc_stop_signal=INT`)
  and waits up to `daemon_timeout=660` for the ordered stop and transit-tunnel
  drain. With no transit tunnels it must complete promptly, remove the pidfile
  and the TUI socket and leave no `i2pd` process.
- `rcctl reload i2pd` must send `SIGHUP` and reload tunnel configuration
  without restarting the process (PID unchanged).
- Repeat after `reboot`; confirm the service is started only when enabled.

## 3. PID file lifecycle

Default path: `/var/i2pd/i2pd.pid`, mode `0600`, content is the daemon PID.

```sh
stat -f '%Sp %Su %Sg %z %N' /var/i2pd/i2pd.pid
/usr/local/bin/i2pd --daemon --service ...      # second instance
```

- The second instance must fail with `Could not lock pid file`, must not
  unlink the first instance's file, and must leave the first instance running.
- `kill -9` the daemon, then start again: the stale file must be reused, not
  rejected, and rewritten with the new PID. Permissions must remain 0600.
- Stop the daemon, replace the pidfile with a symlink to another writable
  file, and start: startup must fail (`O_NOFOLLOW`) and the target must be
  unchanged. Repeat with a directory at the pidfile path (must fail as
  non-regular) and with a regular file belonging to another user (must fail
  to open or lock without truncating it).
- After a deliberate startup failure (for example an
  `openbsd.unveil_file` entry whose parent directory does not exist), the
  pidfile must be removed only if it is still the locked inode.
- Force a transport bind failure (occupy the configured TCP and UDP ports) and
  confirm the process exits with `EXIT_FAILURE`, removes the pidfile and does
  not crash during static destruction. The rollback path now joins the logger
  thread before exit; verify that `Log::~Log()` no longer sees a joinable
  thread in this case. Run this once in foreground mode and once with
  `--daemon`: the waiting parent must exit nonzero and no child may remain.
- While the daemon is stopping, replace the pidfile path with an unrelated
  regular file; the daemon must not unlink that replacement.
- Confirm the PID lock is still held during data persistence (`stop` keeps it
  until `Daemon_Singleton::stop()` returns) and released at process exit.

## 4. Sandbox paths

Run each case from a fresh configuration copy and record `lastcomm` flags
(`P` for pledge violation, `U` for unveil denial) plus `/var/log/daemon`.

- Default `/etc/i2pd/i2pd.conf` with `log = syslog`:
  - startup log lines appear in `/var/log/daemon` after the sandbox is
    applied (validates the `/dev/log` unveil rule);
  - no `U`/`P` flags are recorded for a normal start, a SIGHUP reload and a
    TUI query.
- `log = file` with a logfile inside the datadir, then with an absolute
  logfile outside the datadir listed nowhere: the second must fail only if
  the path was not unveiled; with `openbsd.unveil_file` it must work.
- Custom `tui.socket` inside the datadir; custom absolute `tui.socket`
  outside; a non-existent parent; a path longer than `sun_path`. A custom
  path must be usable when configured (unveiled with `rwc`) and must not
  prevent the router from running headless when creation fails.
- `reseed.file = https://...` must start normally (a URL must not be passed to
  `realpath`) and must actually reseed. `AbsolutePath()` now preserves URLs, so
  the remaining check is dynamic. A local SU3 file outside the datadir must be
  unveiled read-only; a local file whose parent directory does not exist must
  produce a clear startup error.
- Non-default `datadir`, `conf`, `tunconf`, `tunnelsdir` and `certsdir`
  (all absolute) must work, and relative paths must be resolved before the
  daemon `chdir()`.
- `i2pcontrol.enabled = true` with a file certificate/key and with a UNIX
  socket (port 0); a SOCKS outproxy with no port (UNIX socket) must connect.
- I2PControl TLS leaves: existing, partial or delegated `i2pcontrol.cert` and
  `i2pcontrol.key` paths must be read-only (`r`) under unveil; only a
  direct-storage pair with both leaves absent may receive `rwc` for
  create-only startup provisioning. Generation must create both leaves as
  private single-link regular files (`0600`, owned by the service user) without
  ever replacing an existing leaf. Partial, malformed or trailing-data PEM,
  encrypted keys, parseable-but-mismatched pairs, symlinks, hardlinks,
  nonregular files, foreign owners and lax modes must fail startup closed with
  fixed diagnostics that omit paths and key material. With `privsep.artifacts`
  the leaves remain read-only and must already be provisioned; a missing leaf
  must fail closed without local creation. Verify the absence of `U`/`P`
  violations and unchanged file bytes for every negative case.
- UPnP enabled must not produce a pledge violation (`mcast`);
  `/var/run/minissdpd.sock` must be the only extra socket path used.
- `openbsd.unveil_file` with one extra absolute path.
- `openbsd.pledge_file` is a **true subset selector**, never an override or an
  additive escape: when present, the selected tokens are the final runtime
  promise set (in canonical base order), not an addition to the full baseline.
  The bounded (64 KiB) parser accepts space/tab-separated tokens, rejects
  comments, blank lines, empty selections, unknown and forbidden tokens, and
  ignores duplicates. Every token must already be present in the runtime base
  set. The base set is `stdio rpath wpath cpath fattr inet dns unix flock
  recvfd`, plus `mcast` with UPnP and `proc` only while `privsep.log` or
  `privsep.reseedverifier` owns a child to reap; it never contains `exec`,
  `error` or `id`. Runtime selections reject `exec`, `error`, `id`, `chown`,
  `dpath`, `prot_exec`, `pf`, `bpf`, `vmm`, `tty`, `audio`, `video`, `tape`,
  `disklabel`, `drm`, `wroute` and `settime`; `proc` is selectable only when
  it is already in the configured base. Startup keeps the full fixed startup
  superset (with `unveil` when enabled) so reading `openbsd.unveil_file`
  remains valid, and rejects any runtime set that is not a subset of it.
  A runtime selection must also retain the required floor: `stdio rpath wpath
  cpath fattr`, plus `recvfd`, `proc` when reaping is configured and `mcast`
  when UPnP is enabled. Omitting a required promise fails startup explicitly
  instead of silently retaining it or aborting later with a pledge violation.
  - Positive case: a runtime file listing the required floor plus the
    optional promises needed by the configured features (for example `inet
    dns unix flock` for a normal router, or a narrower set for a deployment
    that has disabled the corresponding features) must start, and `ps -o
    pledge -p "$(cat /var/i2pd/i2pd.pid)"` must show that selected subset
    rather than the full runtime baseline.
  - Negative case: `stdio;`, `procc`, a comment line, a blank line, an empty
    file, a runtime `exec`/`error`/`id`/`chown`/`dpath` token, `proc` without
    an owned child, a selection that omits `proc` while `privsep.log` or
    `privsep.reseedverifier` is enabled, and a selection that omits `mcast`
    with UPnP enabled must each fail startup with a bounded diagnostic in
    syslog (daemon stderr is `/dev/null`), remove the pidfile and exit
    nonzero. Repeating a token on several lines must not duplicate it.
- `openbsd.unveil_file` entries are trimmed, must be absolute and NUL-free, and
  may not be `/` either textually or after `realpath()`. A configured datadir
  symlink is intentionally resolved before unveil.
- A root-started daemon with `privsep.enabled`, `privsep.routerstorage`,
  `privsep.artifacts` or an isolated tunnel and no `privsep.user` must fail
  startup with the explicit identity diagnostic instead of silently skipping
  the broker. With `privsep.user`, the delegated data directory must be owned
  by that uid.
- Start the daemon with an `argv[0]` that contains `/` (the rc.d unit and
  service managers already use an absolute path). The executable is frozen
  from `argv[0]`/`realpath` and is never resolved through `$PATH` or `/proc`;
  a bare program name leaves it unset and every worker spawn fails closed.
- Worker identity: `test-privsep-credentials` resolves the current
  account, rejects unknown/uid-0/malformed names, verifies the fixed diagnostic
  and the forked drop (real/effective ids, empty supplementary set). The
  spawn-bound hello is covered by `test-privsep-worker-identity`: 25-byte
  layout, uid/gid mismatch, uid 0, trailing byte and open writer, pinned stdio
  and the one-way `ForbidProcessCreation()` barrier.
- Supervisor/broker: `test-privsep-openbsd-policy` requires a `stdio proc`
  supervisor with no `exec`/`error`, no `proc` in storage/log roles, and a
  runtime promise set that is a subset of the first set. The storage-broker
  builder must fail because the role would require `exec`. The test probes
  that storage cannot `socket(AF_INET)` or `fork()`, that `unveil` after lock
  is `EPERM`, and that `execve("/bin/sh")` from the supervisor is a pledge
  violation.

## 5. TUI and log worker

- TUI socket is mode 0600 and owned by `_i2pd`; the server checks the peer UID
  against the daemon's effective UID (`SO_PEERCRED` on Linux, `getpeereid` on
  OpenBSD) and a different local user must be rejected even if the directory
  allows connect.
- `i2pd-tui` is a same-UID administrative client over that socket: it reads
  status and can issue the closed set of typed administrative and torrent
  commands (including explicit confirmations for mutating verbs). There is no
  generic configuration writer and no arbitrary path/URL write operation;
  confirm that a second UID is rejected and that the same-UID client's
  administrative requests are accepted within the bounded queue.
- With `privsep.enabled = true`, `privsep.log = true` and the OpenBSD sandbox
  enabled, startup must succeed only with `log = file` or `log = syslog` and
  an `_i2pd` service identity. A foreground/stdout sink is rejected at startup
  with a clear diagnostic because worker standard descriptors are pinned to
  `/dev/null`; verify that configuration fails instead of discarding records.
  The supervisor/log pair is spawned while the core is unpledged; verify the
  supervisor has `stdio proc`, its active and reserve workers have their own
  pledge state, the core has no `exec` or `error`, and `proc` is present only
  for `privsep.log` or `privsep.reseedverifier` reaping/signalling. After a
  forced active log-worker exit, reserve promotion must honour the bounded
  restart delay and reset stability accounting from the promoted worker's
  ready time. Exhausting the pre-created reserve must drop logging rather
  than execute a replacement. With both `openbsd.pledge_enabled` and
  `openbsd.unveil_enabled` disabled, the core may restart a dead supervisor;
  with either sandbox active, the process-creation barrier makes supervisor
  replacement terminal without local fallback.
- Run `test-privsep-openbsd-policy`, `test-privsep-credentials`,
  `test-privsep-worker-identity` and `test-privsep-openbsd-imsg` from
  CTest. The policy test forks children and requires a pledge violation when
  the storage policy attempts an AF_INET socket and when the network policy
  attempts to create a persistent file; it also checks pre-opened stream/
  datagram validation, rejects an empty storage unveil root, empty or
  required-omitting pledge selections, `proc` outside a configured
  child-reaping base, and a foreground stdout log policy. The imsg test
  checks validated adoption (`getpeereid`, socket type, CLOEXEC), a versioned
  frame, buffered back-to-back frames, rejected unknown type and descriptor
  ownership on a failed oversized compose.
- With `isolatedstorage=true`, run `test-torrent-storage-openbsd`. It must
  preconfigure detached storage workers before pledge and adopt them
  afterwards by matching the path and directory identity. Verify refusal
  after root replacement, symlink rejection, one-shot replacement, data
  durability and explicit failure after reserve depletion. The manual
  workflow includes this case in the non-root JUnit file.
- Start `i2pd` as root with `privsep.enabled = true`: the worker entrypoint must
  refuse to run with euid 0 and startup must fail. The packaged service must be
  run as `_i2pd`; do not add a root fallback.
- The log worker must own the log file descriptor instead of the router, survive
  router log traffic and restart after a forced log-worker kill according to
  the supervisor policy. If the supervisor itself is killed, the core must not
  attempt a fork under the runtime sandbox; logging stops without local
  fallback. Verify that no log file is recreated by the core.

## 6. Signals and shutdown ordering

```sh
kill -USR1 "$(cat /var/i2pd/i2pd.pid)"   # reopen file log
kill -HUP  "$(cat /var/i2pd/i2pd.pid)"   # reload tunnels
kill -INT  "$(cat /var/i2pd/i2pd.pid)"   # graceful, up to 10 min
kill -TERM "$(cat /var/i2pd/i2pd.pid)"   # ordered immediate shutdown
```

- `SIGUSR1` with a file log must reopen the configured path (rotation test).
  `Log` now snapshots the destination and stream under a mutex, opens the
  replacement outside the lock and swaps it in a short critical section.
  A failed open leaves the previous stream active instead of dropping log
  output. Run the rotation stress procedure below under log load; an in-flight
  record may land in the old file, but no line may be truncated or interleaved
  and the logger must keep writing afterwards.
- `SIGHUP` must not deadlock or race destination threads; the PID must not
  change.
- `SIGINT` must stop accepting transit tunnels; with no transit tunnels the
  process should exit promptly, otherwise within the ten-minute grace period.
  A second `SIGINT` must stop immediately.
- `SIGTERM` must run the full ordered stop (TUI, I2PControl, client, router,
  tunnels, transports, NetDB, logger) and exit before `daemon_timeout`.
- During shutdown, further `SIGTERM`/`SIGINT` must not corrupt state; the PID
  file must disappear only after persistence completes.
- `SIGABRT` (from `abort()` or an external sender) must terminate with the
  default disposition and a nonzero signal status, producing a core if
  configured. It must not be converted into a clean shutdown: the service
  manager has to observe the crash and apply its restart policy.
- `unix.handle_sigtstp` is now registered on OpenBSD and the daemon installs
  TSTP/CONT in its blocked-signal set; verify the main sigwait loop reconnects
  and restores transports on a real host.

### Log rotation stress test

Use `log = file` with `loglevel = debug` and keep normal router traffic (or
repeated TUI status queries) running during the test.

```sh
pid=$(cat /var/i2pd/i2pd.pid)
log=/var/i2pd/i2pd.log
for i in $(seq 1 200); do
	kill -USR1 "$pid"
	sleep 0.01
done
for i in $(seq 1 20); do
	mv "$log" "$log.$i"
	kill -USR1 "$pid"
	sleep 0.05
done
```

- The process must stay alive, `ps -o state,pledge` must not show `P`/`U`, and
  every recreated log must receive new lines after its `SIGUSR1`.
- With the default time format, every line must match
  `^[0-9]{2}:[0-9]{2}:[0-9]{2}@[0-9]{3}/(none|critical|error|warn|info|debug) - `.
  Check all rotated and current files; empty or partial records are failures.
- Repeat a few `SIGUSR1` signals during shutdown (after `SIGTERM` while the
  logger is draining) and confirm there is no deadlock or crash.

## 7. SSU2, MTU and transports

- Start with IPv4 only, then IPv6 only, then dual stack; verify the published
  RouterInfo addresses and `ssu2.mtu4`/`ssu2.mtu6` values with `routerinfo`.
- Set the interface MTU below and above the SSU2 maximum; confirm the
  published value is clamped and survives address updates (the
  `RouterContext::UpdateAddress` path must not overwrite an explicit MTU).
- Verify `getifaddrs()`-based MTU discovery works inside the pledge (no
  `SIOCGIFMTU` ioctl); a pledge violation here is a release blocker.
- Exercise peer tests, relay and hole punching from behind NAT if available.
  Confirm the OpenBSD 2 MiB SSU2 socket-buffer cap does not cause packet loss
  under load.
- Do not change wire formats or transport semantics as part of this
  checklist; record failures for a transport-specific review.

## 8. Evidence to retain

- `uname -a`, package version/revision, `config.status`/CMake cache, compiler
  and LibreSSL/Boost versions.
- `rcctl -d start/stop` output, `ps -o state,pledge`, `fstat -p`, pidfile/socket
  `stat` output.
- Relevant `/var/log/daemon` and `dmesg` lines, `lastcomm` `P`/`U` entries.
- Ktrace of startup if unveil paths need to be enumerated
  (`ktrace -di -f /tmp/i2pd.ktrace /usr/local/sbin/i2pd ...`; inspect the
  `unveil` calls with `kdump`); note that the daemon forks.
- Every negative test with its expected and actual result.

## 9. Historical build/CI notes and published 4.1.0 status

The published `main@800c8627` OpenBSD workflow run `39160543186` is historical
evidence, not candidate validation. It stopped in `privsep/Worker.cpp` because
`getexecname()` was not declared through `<cstdlib>`. The fix added the
OpenBSD `<stdlib.h>` declaration and renamed the private payload codec methods
to `WriteU8`/`WriteU16`/`WriteU32`/`WriteU64BE`/`WriteString` and
`ReadU8`/... to avoid OpenBSD/LibreSSL macro/type collisions; the wire format
was unchanged. The manual OpenBSD workflow builds the complete target graph
and runs the full CTest suite. The 4.1.0 release was compiled and tested on
OpenBSD 8.0 in run `51190985222` (commit
`ebc9f39c1506e5052de67c0719190cdfd6dcc0fa`); earlier pre-release runs remain
historical evidence.

The tree includes `privsep/OpenBSDSandbox.{h,cpp}`,
`privsep/OpenBSDImsg.{h,cpp}`, `tests/test-privsep-openbsd-policy.cpp` and
`tests/test-privsep-openbsd-imsg.cpp`. The imsg test links `libutil` on
OpenBSD. OpenBSD 7.7–7.9 expose `imsg_get()`, while 8.0 replaced it with
`imsgbuf_get()`; the configure probe sets `I2PD_HAVE_IMSGBUF_GET` as a
public definition on `i2pd_privsep` so the adapter and its test compile the
same accessor branch. Verify the selected API in the manual OpenBSD job after
each change. If the selected libutil ABI differs from the adapter assumptions,
correct it from the CI error rather than weakening the version/type checks.

## 10. Not covered by this checklist

- Storage backends exist, but the OpenBSD on-demand torrent broker is
  disabled. Check the [pre-created pool](../torrent/storage-worker.md)
  separately from the retired broker. Network and crypto
  policy profiles do not establish a running process boundary; the router
  still combines external networking and persistent storage authority.
- The log worker can run while the parent sandbox is enabled, but the core
  cannot replace a dead supervisor under the runtime policy.
- Pledge completeness for long-running workloads (reseeding, many peers,
  tunnel churn) still needs soak testing.
- No comparison against OpenBSD-current kernel changes is implied; rerun on
  each supported release.

## See also

- [OpenBSD port template](../../contrib/openbsd/README.md)
- [service management](../service-management.md)
- [build system](../build-system.md)

## Static promise review and remaining boundaries

A static review of the pre-`38068e8d` launcher behavior against the current
tree found these promise dispositions. The project maintains a single
OpenBSD port template under `contrib/openbsd`; no external ports tree is
modified by this review.

| Port / role | Earlier `exec` / `error` | Current disposition | Required OpenBSD evidence |
|---|---|---|---|
| OpenI2Pd core | Startup could grant `exec`; `error` was a known token, with no generated grant found | All children precede first pledge; startup/runtime builders reject both; null execpromises | Startup unwind, reseed, shutdown and long-running workload |
| Log supervisor | `exec` supported replacement; no generated `error` found | `stdio proc`; one active and one reserve child, both configured before pledge; no replacement exec; promotion honors backoff and restarts readiness accounting | Reserve promotion, child reaping and bounded log loss after exhaustion |
| Torrent storage broker | `stdio proc exec sendfd`; no generated `error` found | Broker role refused, pre-created storage workers use inherited roots | Worker provisioning requires manual validation |
| Storage/log workers | Neither generated promise found | Typed IPC and role-specific storage/log descriptors; install their own policy after startup exec | Descriptor authority, filesystem confinement and negative capability tests |
| Network/crypto/admin profiles | Neither generated promise found | Policy definitions only; no complete isolated network/router architecture | Actual worker implementation and capability tests |
| Linux, Windows, Android | No pledge API in these ports | Existing platform confinement is separate; no pledge promise added | Platform-specific CI and device checks, not OpenBSD evidence |

`proc` still permits process operations at the kernel boundary; retaining it
for reaping is not proof of fork prohibition. The one-way shared launcher
barrier is an additional application invariant, not a kernel replacement.
The core still has networking and persistent write authority. No general
launcher service or arbitrary executable/path IPC operation is provided.

The UDPTunnel receive-buffer hardening bounds both consumers' buffer requests
to OpenBSD's default 2 MiB socket ceiling. Existing rollback controls witness
checkpoint entry and exercise UDPSession option admission. No pledge/unveil
change or ignored socket error is part of that correction, and source review
does not supply runtime evidence.

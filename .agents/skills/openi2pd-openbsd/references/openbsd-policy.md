<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd OpenBSD policy map.
-->
# OpenBSD policy and validation map

Use with `SKILL.md`. This is a source-level map; runtime/VM validation remains
manual CI work.

## Policy ownership

| Component | File | Rule |
|---|---|---|
| Startup/runtime | `daemon/UnixDaemon.cpp` | create every worker unpledged, install first pledge with `unveil`, then drop to runtime; no `exec`/`error`/`id` |
| Core runtime | `daemon/UnixDaemon.cpp` | runtime set must be a strict subset of first; retain `proc` only for supervisor reaping, `recvfd` only for supervised storage; no `exec`/`error`/`id`/`chown`/`unveil` |
| Supervisor | `privsep/OpenBSDSandbox.*` | `stdio proc` only; owns one active and one reserve pre-created log worker, promotes without exec; no `unix`, never opens router/log payload |
| Storage broker | `privsep/Supervisor.cpp` | disabled: worker creation required `exec`; isolated torrent storage fails closed until an exec-free pre-created pool exists |
| Log worker | `privsep/LogWorker.*` | own `unveil` + `pledge` after exec; only configured sink |
| Storage supervisor | `privsep/TorrentStorage.*`, `Supervisor.*` | pre-pledge root authorization; fd4 inherited root; socket-only return |
| Storage worker | `libi2pd_client/TorrentStorageWorker.*` | own storage-only policy before ACK; no network/exec |
| Service | `contrib/openbsd/i2pd.rc`, `i2pd.login` | non-default user/datadir, foreground daemon, no TUI service |

## Non-negotiable rules

- No post-pledge worker respawn/exec; a lost storage worker is terminal until
  daemon restart. Current framing is protocol v8; router-storage reads use
  v7 fixed-file requests (IDs 1..4), data-storage report listing uses v8
  types 48/49, and private-input selectors are capped at 96 bytes with
  legacy v6/v7 ceilings retained. I2PControl credential artifact kind
  14/private class 21 requires the `I2P0` absence-marker anti-spoof check;
  Sybil kinds 15/16 and classes 22/23 use `SYB0` for the fixed blocklist
  leaf and no absence marker for reports, with both fixed directories
  pre-created before pledge/sandbox.
- No `SCM_RIGHTS` directory descriptor after `pledge`.
- No `execpromises` assumption for a child that must install its own policy.
- No unsandboxed fallback when isolated storage was requested.
- No `exec` or `error` in any policy; no generic `proc` in the core runtime policy.
- No new unveiled path without a matching configured capability.
- No LibreSSL build that advertises an unavailable PQ type.

## Port template

`contrib/openbsd/port/` carries the external `net/i2pd` merge template:
`Makefile` (CMake/Ninja, `I2PD_SERVICE_MANAGER=none`, hardening), `PLIST`
(`@newgroup`/`@newuser`/`@rcscript`/`@sample`/certificates) and `pkg/README`.
It is not installed by CMake. A port build, `pkg_create`, `pkg_add`, `rcctl`
and LibreSSL runtime checks remain separate manual evidence.

## Validation checklist

These dynamic checks run only in manually dispatched GitHub Actions CI on
the published revision; never compile, execute them or run project
scripts/validators/compiler `-fsyntax-only` locally.

1. Build with the CMake/Ninja graph on OpenBSD and run full CTest.
2. Verify rc.d start/stop/restart/status/reload and foreground behavior.
3. Check pidfile creation/removal and stale-pid handling.
4. Check configured datadir, log, socket and temporary paths are unveiled.
5. Test TUI socket mode/owner, log worker restart and supervisor death.
6. Send SIGTERM/SIGINT and check shutdown ordering, child reaping and no
   orphan socket/pidfile.
7. Check SSU2 MTU/IPv6/peer-test behavior on a controlled network.
8. Retain command output, run id, revision and environment as evidence.

## Required tests

- `test-privsep-openbsd-policy`
- `test-privsep-openbsd-imsg`
- `test-torrent-storage-openbsd`
- `test-privsep-protocol`, `test-privsep-log` where the shared channel changes
- SSU2/transport regressions when MTU/address behavior changes

All are prepared statically. Only `build-openbsd.yml` on a published revision
can provide dynamic evidence; do not infer it from a Linux run.

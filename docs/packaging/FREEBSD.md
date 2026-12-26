<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/FREEBSD.

Documents the blocked FreeBSD portability and packaging design; no
support, package or ports recipe is claimed.
-->

# FreeBSD portability status

FreeBSD is **not supported** by the current openi2pd tree. This page is
a blocked portability and packaging design record, not a recipe or
support claim. The design documentation is **Implemented / static**,
while FreeBSD build, package and service validation are **Blocked** and
remain **Pending CI compilation** and **Pending CI tests** if the
platform gate is later changed. No `ports` recipe, `pkg` package, rc.d
script or runtime result exists for FreeBSD.

## Current blockers

- **CMake platform gate.** [`build/CMakeLists.txt`](../../build/CMakeLists.txt)
  allows only `Windows`, `Linux`, `OpenBSD` and `Android` before
  configuring targets and rejects `FreeBSD` with `FATAL_ERROR`.
  Bypassing that gate locally is forbidden; a real port requires a
  reviewed CMake/source audit and a separate change to the supported
  platform matrix.
- **Service-manager mismatch.** The selectable Linux definitions target
  fixed `/usr/bin/i2pd`, `/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd`
  and `/usr/share/i2pd` paths with systemd, OpenRC, runit, s6, SysV or
  dinit. The OpenBSD [`i2pd.rc`](../../contrib/openbsd/i2pd.rc) uses
  OpenBSD `/etc/rc.d/rc.subr`, `_i2pd` login class and `/var/i2pd`;
  it is not a FreeBSD rc.d script. There is no FreeBSD `rc.d` service
  under `/usr/local/etc/rc.d`, no `/etc/rc.conf` integration and no
  FreeBSD package `PLIST`/`@sample` layout. CMake
  `I2PD_SERVICE_MANAGER` must not be treated as FreeBSD support.
- **Account and path policy.** FreeBSD ports typically use a dedicated
  service account and `/usr/local/etc`/`/var/db` paths, while the
  project preserves Linux `/etc/i2pd` and `/var/lib/i2pd` identifiers
  and the OpenBSD `_i2pd` + `/var/i2pd` pair. Choosing FreeBSD paths,
  account name, directory modes, rc.d stop budget and upgrade layout
  requires an explicit compatibility/migration design rather than
  silently reusing another platform's paths.
- **Privilege separation and sandboxing.** The optional Linux worker
  roles rely on Landlock, seccomp, capability sets and Linux namespace
  behavior; OpenBSD uses `pledge`/`unveil` and login-class resource
  limits. Neither sandbox is available on FreeBSD. FreeBSD Capsicum,
  jails or a MAC policy are not implemented in `privsep/` or the
  packaging layer, so the existing partial separation claims do not
  transfer to FreeBSD. The TUI/IPC peer-credential path mentions a
  `getpeereid` fallback for BSD systems in [TUI and IPC](../tui-ipc.md),
  but that is not a full daemon/sandbox portability audit.
- **Build and dependency floor.** A FreeBSD host needs C++23-capable
  Clang/libc++, CMake 3.24+, Ninja, Boost 1.81+ with compiled JSON/URL,
  OpenSSL 3.0.2+ or LibreSSL 4.0+, zlib 1.2.11+, MiniUPnPc 2.2.6+ and
  ncursesw. FreeBSD base tools and ports package versions at a chosen
  release snapshot are unverified, and no binary/package
  reproducibility evidence exists.
- **Pidfile, locking and native integration.** Linux `/proc` checks,
  OpenBSD `lockf`/rc.d assumptions and Linux runtime-directory ownership
  must be re-audited for FreeBSD. Do not assume the Linux or OpenBSD
  definitions are drop-in compatible.

## Prerequisites before a recipe

1. Add a reviewed platform portability change to
   [`build/CMakeLists.txt`](../../build/CMakeLists.txt) and the C++
  sources, including socket, credential, locking, signal and sandbox
  implementations, then obtain a clean FreeBSD build and full CTest
  result in manual CI.
2. Design the FreeBSD service definition (`rc.d`, `service`, `rc.conf`
  enablement, `SIGINT`/660-second stop or the platform's equivalent
  drain budget), service account/group, configuration/data/runtime/log
   paths and `0700` directory policy without silently renaming
  persisted identifiers.
3. Define a `ports`/`pkg` skeleton with `PLIST`, sample configuration,
  licence/notice files, dependency declaration and staged build/install
  checks; do not publish it until manual package install, upgrade,
  service stop/start and uninstall tests pass.
4. Document whether FreeBSD remains source-only or becomes a supported
  portability target; keep the [compatibility matrix](COMPATIBILITY.md)
  and [init systems](INIT-SYSTEMS.md) statuses in step.

## Current evidence

No FreeBSD recipe exists under `contrib/freebsd/`. No build, CTest,
`pkg` install, rc.d service, sandbox or runtime check has run. Use
upstream i2pd packaging only with the understanding that it is not an
openi2pd binary and does not include the fork's changes. FreeBSD
remains **Blocked** and is outside the maintained supported platforms;
see [Installing openi2pd](../user-guide/install.md) and the
[packaging overview](README.md) for the current scope.

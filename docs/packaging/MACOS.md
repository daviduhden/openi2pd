<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/MACOS.

Documents the blocked macOS/Darwin portability and packaging design; no
support, formula or bottle is claimed.
-->

# macOS portability status

macOS (Darwin) is **not supported** by the current openi2pd tree. This
page is a blocked portability and packaging design record; it is not a
macOS build guide, launchd recipe or Homebrew formula. The design
documentation is **Implemented / static**, while macOS build, package
and service validation are **Blocked** and would remain **Pending CI compilation**
and **Pending CI tests** after a platform port. No macOS
binary, bottle, formula change or runtime result exists for this
revision.

## Current blockers

- **CMake platform gate.** [`build/CMakeLists.txt`](../../build/CMakeLists.txt)
  accepts only `Windows`, `Linux`, `OpenBSD` and `Android` before
  configuring targets and rejects Darwin. A real macOS port requires a
  reviewed CMake/source portability change; agents must not bypass the
  gate locally.
- **Homebrew formula is Linux-only.** The maintained
  [`contrib/homebrew/Formula/openi2pd.rb`](../../contrib/homebrew/Formula/openi2pd.rb)
  and tap declare `depends_on :linux`; no macOS bottle is built or
  published. On macOS, `brew install i2pd` installs the upstream
  PurpleI2P formula, not openi2pd. Do not change that guard or publish
  a bottle without a validated macOS port and separate authorization.
- **No launchd service or path design.** Linux systemd/OpenRC/runit/s6
  definitions and their `/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd`,
  `/var/log/i2pd` and `i2pd` account assumptions do not apply to macOS.
  There is no launchd property list, bundle/service label, `launchctl`
  command, `/Library/LaunchDaemons` installation, `/usr/local/etc`
  Homebrew path layout or separation between user and system state.
  macOS does not have Linux `sysusers.d`/`tmpfiles.d`, and creating a
  system `i2pd` user/group requires a documented privileged installer
  step. A preserved-service-identity decision for launchd is pending.
- **Sandbox and IPC parity.** Linux Landlock/seccomp/capabilities and
  OpenBSD `pledge`/`unveil` are unavailable on macOS; the optional
  worker roles have no Darwin sandbox backend. The TUI IPC peer check
  has a `getpeereid` path for BSD/macOS in [TUI and IPC](../tui-ipc.md),
  and local sockets are used on Unix, but `/proc` assumptions, pidfile
  locking, signal behavior, fork/exec worker startup and any sandbox
  profile require a Darwin-specific security review. The core remains
  non-globally-separated on supported platforms; that limitation must
  not be overstated as macOS confinement.
- **Build/dependency floor.** macOS needs a C++23-capable Apple Clang
  or Homebrew LLVM, CMake 3.24+, Ninja, Boost 1.81+ with compiled
  JSON/URL, OpenSSL 3.0.2+ (system LibreSSL does not meet the floor on
  all releases), zlib, MiniUPnPc 2.2.6+ and ncursesw. Toolchain and
  dependency availability, arm64/x86_64 behavior, rpath/signing and
  notarization are unvalidated; no universal or per-architecture
  artifact is claimed.
- **Security and distribution policy.** Homebrew's prefix/Cellar layout,
  code signing, Gatekeeper/quarantine, launchd credentials, log paths and
  upgrade/uninstall preservation of user state require an explicit
  design and manual macOS validation. No macOS support is implied by
  BSD-derived shared code.

## Prerequisites before a recipe

1. Complete a Darwin source/CMake portability audit and implement
   platform gates, socket/credential handling, pidfile/locking and
   sandbox policy; obtain clean macOS manual CI build and CTest evidence.
2. Decide the launchd service contract (system daemon versus per-user
   agent, preserved service label, `i2pd` account or Homebrew user,
   `SIGINT`/660-second stop budget, log destination, path ownership
   and upgrade behavior) and document it before writing a plist.
3. Decide configuration/data paths and whether a future Homebrew formula
   remains Linux-only or gains a separately validated macOS variant with
   signed/notarized artifacts. Do not remove `depends_on :linux` as a
   speculative change.
4. Add package-manager/installer tests for clean install, upgrade,
   configuration/state preservation, service stop/start, CHM/manual
   equivalent documentation and uninstall; record exact manual CI runs
   before claiming support.

## Current evidence

No macOS recipe, launchd plist or bottle exists. No macOS build, CTest,
`launchctl`, Homebrew formula test, sandbox or runtime check has run for
openi2pd. Keep [Homebrew on Linux](HOMEBREW.md), the
[compatibility matrix](COMPATIBILITY.md), [init systems](INIT-SYSTEMS.md)
and [platform parity](../parity/platforms.md) aligned if that changes.
macOS remains **Blocked** and outside the supported platforms; see
[Installing openi2pd](../user-guide/install.md).

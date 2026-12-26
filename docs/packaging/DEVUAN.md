<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/DEVUAN.

Documents Devuan compatibility of the common Debian source package,
SysVinit operation and OpenRC/runit alternatives.
-->

# Devuan packages

Devuan uses the common Debian source package in [`debian/`](../../debian);
there is no `devuan/` overlay. The package installs `i2pd` and `i2pd-tui`
with the same binaries, configuration, state paths and preserved `i2pd`
identifiers described in [Debian packages](DEBIAN.md).

This documentation is **Implemented / static**. Historical manual run
`51612707008` on `79cf34a95` passed the Devuan stable/testing/unstable
container build/install/reinstall/smoke/remove/purge and autopkgtest lanes
for the earlier metadata revision. The current Debian metadata and
derivative-fixture corrections (including the policy-rc.d assertion) remain
**Pending CI compilation** and **Pending CI tests** until a fresh manual
dispatch passes. SysVinit service start/stop, AppArmor enforcing and
OpenRC/runit runtime integration were not started and remain **Pending CI**.
The package is not published in any Devuan repository, and no Devuan-specific
apt channel is configured. The validated 4.1.0 release artifacts remain
historical evidence; the product version under review is 4.2.0.

## Devuan releases and package baseline

The current distribution metadata used for this static review is:

| Devuan release | Debian base | Notes |
|---|---|---|
| Excalibur 6 (stable; 6.1 point release in January 2026) | Debian 13 Trixie | SysVinit default; merged `/usr` is compulsory. Static metadata reviewed: debhelper 13.24.2 (includes `dh-sequence-installsysusers`), `init-system-helpers` 1.68, `adduser` 3.152, `systemd-standalone-sysusers` 257, `opensysusers` 0.7.3, `dh-apparmor` 4.1, OpenRC 0.56 and runit 2.2.0 are available in the Devuan suite. This is the supported target; historical container rows passed in run `51612707008` on `79cf34a95`, while current metadata/fixture corrections remain pending. |
| Daedalus 5 (oldstable/LTS) | Debian 12 Bookworm | `g++-12`, no `clang-17`; Boost 1.74 and no `libboost-json-dev`/`libboost-url-dev`. The project's C++23 GCC 13 floor and Boost 1.81 JSON/URL floor mean **Daedalus is not buildable with the declared dependencies**; a newer toolchain/Boost backport path is required and unverified. |
| Freia (testing) | Debian Forky | Rolling test base; historical container install checks passed in run `51612707008` on `79cf34a95`; current metadata/fixture corrections await fresh CI. |
| Ceres (unstable) | Debian Sid | Rolling development base; historical container install checks passed in run `51612707008` on `79cf34a95`; current metadata/fixture corrections await fresh CI. |

These version mappings and repository properties are static research;
confirm them in the actual target image before relying on a build or install.
Devuan repositories exclude the `systemd` binary package (some libraries
such as `libsystemd0` may remain), and systemd is not PID 1, so the systemd
unit shipped by the common package is inert and the SysVinit integration is
the supported service path. Static guards in `debian/rules` avoid the
non-systemd dependency problem: it overrides `dh_installsysusers` to install
`debian/i2pd.sysusers` directly (the helper has no `--no-scripts` option),
omitting the generated `systemd-sysusers` script and its `systemd |
systemd-standalone-sysusers` dependency; `dh_installtmpfiles` is not called
(the static policy is copied directly); and `dh_installsystemd` is guarded
and uses its standard snippets, whose `deb-systemd-invoke` actions are
inert without systemd or when `policy-rc.d` denies them. `debian/postinst`
creates the account with `getent`/`addgroup`/`adduser`. The
Debian compatibility matrix and non-systemd decisions are summarized in
[`debian/README.source`](../../debian/README.source) and await an actual
Devuan container/host run.

## Installation and service integration

The common package installs the same files as on Debian:

- `/usr/bin/i2pd`, the native tools and `/usr/bin/i2pdctl`;
- `/etc/i2pd/i2pd.conf`, `tunnels.conf`, `tunnels.conf.d/` and
  `subscriptions.txt`;
- `/etc/default/i2pd` for the SysV init script;
- `/etc/init.d/i2pd` (the canonical `contrib/sysvinit/i2pd` script) and
  `/usr/lib/systemd/system/i2pd.service` (inert without systemd);
- sysusers/tmpfiles snippets (inert without systemd) and the AppArmor
  router profile under `/etc/apparmor.d/usr.bin.i2pd` when AppArmor is
  available;
- `i2pd-tui` as a separate binary package with its own
  `/etc/apparmor.d/usr.bin.i2pd-tui` profile and no service files.

`debian/postinst` is the authoritative account and directory setup on
Devuan because `systemd-sysusers` and `systemd-tmpfiles` do not run. It
creates the `i2pd` group/user with `addgroup`/`adduser` when missing and
creates `/var/lib/i2pd`, `/var/log/i2pd` and `/run/i2pd` with mode `0700`
and owner `i2pd:i2pd`, respecting administrator `dpkg-statoverride` entries
and existing modes. `debian/postrm` removes state only on `purge` and keeps
administrator-added files under `/etc/i2pd` while removing package-owned
conffiles. The
`systemd` package is not normally installed on Devuan; make sure the local
installation does not pull it in. The package's `Pre-Depends` uses
`init-system-helpers`, which supports SysV tooling.

Build and install locally with the same commands as Debian:

```sh
dpkg-buildpackage -us -uc -b
sudo apt install ./i2pd_4.2.0-1_amd64.deb ./i2pd-tui_4.2.0-1_amd64.deb
```

On Devuan, verify the service through SysVinit rather than systemd:

```sh
sudo update-rc.d i2pd defaults
sudo service i2pd start
sudo service i2pd status
sudo service i2pd reload
sudo service i2pd stop
```

The SysV script runs the foreground daemon as `i2pd`, reads
`/etc/default/i2pd`, supports `file`, `syslog` and `stdout` logging, sends
`SIGHUP` for tunnel reload and `SIGINT` for the graceful stop with a
660-second budget. `I2PD_ENABLED=no` in `/etc/default/i2pd` disables start
through the script; do not enable both the SysV script and a manually
installed alternative manager. A non-root SysV invocation on a host with a
tmpfs-backed `/run` may lack permission to create `/run/i2pd` and the pid
file; the intended limitation and permission path are pending a fix and
validation, so use the root service action in the meantime.

## Autopkgtest and dependency behavior

[`debian/tests/control`](../../debian/tests/control) now declares
`Depends: @, i2pd-tui, perl, openssl, apparmor-utils,
desktop-file-utils, systemd | sysvinit-core`, so the control can resolve on
Devuan and other non-systemd systems while
`debian/tests/smoke` skips `systemd-analyze` when it is unavailable. The
obsolete `Testsuite: autopkgtest` field is not present in
`debian/control`; DEP-8 metadata lives only in `debian/tests/control` and is
validated by the static packaging checker. The Debian manual `packaging.yml`
job runs on Ubuntu and exercises systemd, not Devuan's SysVinit PID 1. The
manual `debian-derivatives.yml` workflow uses Devuan
stable/testing/unstable containers, enables `RUN_AUTOPKGTEST=1` and tests
install/reinstall/remove/purge and SysV script syntax without starting the
router; it fails explicitly if the Devuan image cannot provide
`autopkgtest`. Before package operations it replaces any image-provided
`/usr/sbin/policy-rc.d` with an executable script returning 101 and asserts
that result, removing any implicit `invoke-rc.d` service start path.
Historical run `51612707008` on `79cf34a95` passed the Devuan
stable/testing/unstable derivative containers as well as Debian and Ubuntu
rows; the current metadata/fixture corrections await fresh CI, and service
start and AppArmor enforcing remain **Pending CI tests** in the
[compatibility matrix](COMPATIBILITY.md).

## Optional OpenRC and runit

The repository provides native OpenRC and runit definitions under
`contrib/openrc/` and `contrib/runit/` and the CMake `Service` component can
select `openrc` or `runit` (`-DI2PD_SERVICE_MANAGER=openrc` or `runit`).
The common Debian binary package does not install those definitions; it
installs the SysV script plus the inert systemd unit. OpenRC on Devuan can
use the SysV/LSB compatibility path (`rc-service`/`rc-update` via the init
script) or a manually installed OpenRC runscript from `contrib/openrc/`.
For runit on Devuan, do not link to `/var/service` (the Debian/s6 convention
used in the contrib README); Devuan's runsvdir uses `/etc/service` or
`/etc/runit/runsvdir/default`, and the native enable command is:

```sh
sudo update-service --add /etc/sv/i2pd
```

(or manually link the reviewed `contrib/runit/i2pd` tree into the active
`runsvdir` service directory). The Debian package does not ship a native
runit service; copy and review the definition and remove or disable the SysV
script so only one manager controls `i2pd`. The OpenRC runscript uses
`supervise-daemon` and `/etc/conf.d/i2pd`, not `/etc/default/i2pd`; the runit
tree uses `/etc/sv/i2pd` with `runsv` and a `log/` service. Both preserve
`/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd` and the `i2pd` account, and
neither creates the account itself. See [Init systems](INIT-SYSTEMS.md) and
the per-manager READMEs under `contrib/openrc/`, `contrib/runit/` and
`contrib/s6/`.

## AppArmor on Devuan

AppArmor is optional (`Suggests: apparmor`) and may be enabled on Devuan
kernels with the distribution AppArmor stack. The common packages install
the router and TUI profiles through `dh_apparmor`; if AppArmor is absent,
the files are present but unenforced. Do not switch to complain mode, mark
the domain unconfined or disable enforcement as a workaround. The worker
re-exec uses
the same executable path and therefore remains in one profile without
separate worker hats; see [AppArmor profiles](APPARMOR.md). No Devuan
AppArmor enforcing run is available as evidence.

## Known limitations and open items

- Devuan repository publication does not exist; install only locally built
  or independently verified packages.
- Devuan package install/reinstall/smoke/remove/purge and script syntax
  passed historically in run `51612707008` on `79cf34a95`; the current
  metadata/fixture corrections await fresh manual CI, and SysVinit
  start/stop/reload and `update-rc.d` enable/disable and
  `pkexec`/non-root SysV tmpfs `/run/i2pd` behavior remain **Pending CI
  tests** on a booted Devuan host.
- Excalibur's compulsory merged `/usr` and absence of systemd packages were
  exercised by the Devuan stable container recipe; a full VM boot/service
  test remains pending.
- OpenRC/runit on Devuan are supported only as manually installed
  definitions; no Devuan-specific package fields select them automatically.
- Daedalus's default GCC 12 and Boost 1.74 without compiled
  `libboost-json-dev`/`libboost-url-dev` do not meet the C++23/Boost floors.
- Static Debian packages may omit AppArmor/SELinux policy; adding policy to
  static packages is a pending decision, not security parity.

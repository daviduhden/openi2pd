<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/INIT-SYSTEMS.

Documents distribution selection of the native init-system definitions and
the pending validation status without duplicating the service matrix.
-->

# Init systems and distribution selection

This page maps distributions and packaging formats to the native service
definitions installed from `contrib/`. The runtime contracts (signals, the
660-second stop budget, exit codes, account/path defaults, manager
supervision and readiness limits) are owned by
[Service management](../service-management.md); do not duplicate that
matrix here. The current packaging additions are **Implemented / static**,
**Pending CI compilation** and **Pending CI tests**. The published 4.1.0
artifacts and its manual validation matrix remain historical evidence in
the [4.1.0 readiness register](../release/4.1.0-readiness.md); no package,
service-manager start/stop, VM or device run validates the new layouts.

## Selection model

The CMake `Service` component installs exactly one Linux definition when
`I2PD_SERVICE_MANAGER` selects `systemd`, `openrc`, `runit`, `s6`, `s6-rc`,
`shepherd`, `sysvinit` or `dinit`. `none` installs no service. Upstart
remains an unselected sample in `contrib/upstart`; it is never installed by
CMake and must not be described as a selectable manager.

- `I2PD_SERVICE_DIR` overrides the manager's default destination. Use it
  for distribution-specific directories such as Artix `/etc/runit/sv` or
  `/etc/s6/sv`, rather than editing the installed copy.
- `I2PD_SERVICE_CONFDIR` relocates OpenRC's `/etc/conf.d` file; it does not
  relocate `/etc/i2pd`.
- `I2PD_INSTALL_SYSUSERS=ON` and `I2PD_INSTALL_TMPFILES=ON` install the
  declarative account/directory snippets in `lib/sysusers.d/i2pd.conf` and
  `lib/tmpfiles.d/i2pd.conf` without selecting the systemd unit. They are
  useful only where a compatible users/tmpfiles implementation runs; an
  init script that creates the paths itself does not need them.
- `I2PD_S6RC_BASE_DEPENDENCY=OFF` omits the optional s6-rc
  `dependencies.d/base` marker when the target database does not define a
  `base` bundle.

Packages install one definition for the `i2pd` service name and must not
enable or start the router automatically at package-install time. Confirm
the staged files from the install manifest rather than assuming a
distribution path; the definitions use fixed `/usr/bin/i2pd`, `/etc/i2pd`,
`/var/lib/i2pd`, `/run/i2pd`, `/var/log/i2pd` and
`/usr/share/i2pd/certificates` paths on Linux. The `i2pd-tui` client is
never a service.

## Distribution selection

| Distribution or packaging | Init system and selection | Installed definition/layout | Notes and pending evidence |
|---|---|---|---|
| Debian (common `debian/`) | systemd default; SysV compatibility script also packaged | Package builds with `I2PD_SERVICE_MANAGER=none`; debhelper installs `i2pd.service` (with standard `dh_installsystemd` snippets), `/etc/init.d/i2pd` and `/etc/default/i2pd`, plus direct sysusers/tmpfiles policy | Debian packaging revision `4.1.0-2`; package install/upgrade/remove/purge, AppArmor, lintian and autopkgtest results from 4.1.0 are historical; rerun for new revisions. Only one manager should own the service. |
| Devuan | SysVinit default; systemd unit inert | Same common package: `/etc/init.d/i2pd` and `/etc/default/i2pd`; no `systemd` package required at runtime | SysV `start`/`stop`/`restart`/`reload` require root because `/run/i2pd` is created on root start. Devuan runit uses `update-service --add /etc/sv/i2pd` (or `/etc/service`/`/etc/runit/runsvdir/default`), not `/var/service`; Devuan packages can select OpenRC/runit/dinit with matching `I2PD_SERVICE_DIR` values. OpenRC can run an LSB script through compatibility, but enable one definition only. The manual workflow requests autopkgtest on Devuan and fails clearly if unavailable; package/service validation is pending. |
| Ubuntu | systemd default | Same common Debian package and systemd/SysV paths | 24.04, 26.04 and 26.10 are represented in `debian-derivatives.yml`; no PPA or Ubuntu-specific service change, and package/service validation is pending. |
| Fedora 44/45/Rawhide | systemd | `I2PD_SERVICE_MANAGER=systemd`; `i2pd.service`, `/usr/lib/sysusers.d/i2pd.conf` and `/usr/lib/tmpfiles.d/i2pd.conf` in the `i2pd` package | Declarative account/directory policy, no `/var` payload, no automatic enable/start on install; SELinux policy is the separate `i2pd-selinux` package. RPM/Mock/VM/SELinux enforcing validation remains pending; see [Fedora RPM packages](FEDORA.md). |
| Fedora Atomic / bootc | systemd | Same RPM set baked into the image or layered with `rpm-ostree` | Unit stays inactive unless the image/administrator enables it; `/etc/i2pd` is mutable configuration and `/var/lib/i2pd` persists. Bootc/rpm-ostree VM validation is pending; see [Fedora Atomic and bootc](FEDORA-ATOMIC.md). |
| Arch Linux | systemd | Native Arch package installs the systemd unit and declarative snippets; CMake `-DI2PD_SERVICE_MANAGER=systemd` | Package must not auto-enable/start the service. Arch `makepkg`/namcap/clean-chroot validation is pending; see [Arch Linux packages](ARCH.md). |
| Artix Linux (OpenRC) | OpenRC | CMake `-DI2PD_SERVICE_MANAGER=openrc` installs `/etc/init.d/i2pd` and `/etc/conf.d/i2pd`; the in-tree Artix base recipe uses `none` and `openi2pd-openrc` installs the adapted files | OpenRC stops with `SIGTERM` by default and accepts `stopsig="SIGINT"` for the graceful drain; both map to a 660 s `retry` budget and the script unsets `stopsig`. Package creates the account/directories or uses a compatible policy; no automatic start. |
| Artix Linux (runit) | runit | CMake `-DI2PD_SERVICE_MANAGER=runit -DI2PD_SERVICE_DIR=/etc/runit/sv` installs `/etc/runit/sv/i2pd/`; `openi2pd-runit` installs the same tree | Link into the active runsvdir (`/run/runit/service/i2pd` or `/etc/runit/runsvdir/default/i2pd`). The service has no `down-signal`/timeout; `SIGINT` manual drain is documented in [Service management](../service-management.md#runit). |
| Artix Linux (s6/s6-rc) | s6-rc source tree under `/etc/s6/sv` | CMake `-DI2PD_SERVICE_MANAGER=s6-rc -DI2PD_SERVICE_DIR=/etc/s6/sv -DI2PD_S6RC_BASE_DEPENDENCY=OFF` installs `/etc/s6/sv/i2pd/`; `openi2pd-s6` installs that source tree | Use Artix `s6-base` tooling or `s6-rc-compile` with local source directories; do not point `s6-svscan` at the source tree. Plain `s6` is the generic `/etc/s6/service/i2pd` layout, not the Artix source directory. |
| Artix Linux (dinit) | dinit | CMake `-DI2PD_SERVICE_MANAGER=dinit` installs `/etc/dinit.d/i2pd`; `openi2pd-dinit` installs the descriptor separately | Minimum dinit 0.19 (`openi2pd-dinit` declares `dinit>=0.19`); `dinitctl enable i2pd` and `dinitctl start i2pd`; Artix ordering uses `local.target`/`network.target`/`login.target`. Pre-create the `0700` directories and account; dinit has no per-service umask. No automatic start. |
| Homebrew on Linux | user systemd instance via `brew services` | Formula builds source with CMake; user unit lives under the installing user, not a system `i2pd` account | Do not run `brew services` with sudo; prefix paths stay below `$(brew --prefix)`, and the formula service declares a 660-second stop timeout. The user unit does not carry the packaged `KillSignal=SIGINT`/`KillMode=mixed` hardening, so `brew services stop` normally uses `SIGTERM` rather than the guaranteed transit-drain path. No system user, sysusers/tmpfiles, or SELinux/AppArmor policy. See [Homebrew on Linux](HOMEBREW.md). |
| OpenBSD | rc.d (`contrib/openbsd/i2pd.rc`) | Not selected by `I2PD_SERVICE_MANAGER`; installed as `/etc/rc.d/i2pd` by the port with `/var/i2pd` and `_i2pd` login class | `rcctl enable/start/stop/check/reload`, `rc_stop_signal=INT`, `daemon_timeout=660`, `--foreground --service`, syslog. `pkg_add`, pledge/unveil and rcctl validation remain pending; see [OpenBSD validation](../security/openbsd-validation.md). |

## dinit: sample to supported manager

The dinit description was previously an unselected sample in `contrib/dinit`.
It is now selectable with `-DI2PD_SERVICE_MANAGER=dinit` and installs
unchanged as `${CMAKE_INSTALL_SYSCONFDIR}/dinit.d/i2pd` (normally
`/etc/dinit.d/i2pd`; no `.service` suffix). The minimum supported release is
dinit 0.19 because `restart = on-failure` was added there; 0.17 and 0.18
silently interpret that value as disabled. The descriptor uses
`type = process`, `run-as = i2pd`, `/var/lib/i2pd` as working directory,
explicit configuration/data/certificate/pidfile paths, a private captured log
file, bounded restart (`5` in `300 s`), `term-signal = INT`,
`stop-timeout = 660`, `rlimit-nofile = 8192` and
`options: signal-process-only` so the stop signal and escalation stay on the
main process. It has no `--daemon`, no readiness protocol or notification,
no per-service umask; packaging must create `/var/lib/i2pd`, `/run/i2pd` and
`/var/log/i2pd` with mode `0700` owned by `i2pd:i2pd`, and the `i2pd`
account's primary group must be `i2pd`. Installation does not enable or
start the service. See `contrib/dinit/README.md` for commands and
limitations. No dinit-check or live dinit start/stop has been validated.

## Limitations and pending validation

All new definitions and fixes are reviewed statically only. `tests/check-services.cmake`
is a compile-free source contract; it does not start a service, run
`systemd-analyze`, `dinit-check`, `shellcheck`/`sh -n` (run separately in the
manual packaging lane) or inspect a live process. Pending manual evidence
includes:

- the service-install matrix for all selectable managers including dinit,
  and rejection of the unselected Upstart sample;
- Debian/Devuan/Ubuntu package build, install/upgrade/remove/purge, AppArmor
  and SysVinit/runit/OpenRC service execution;
- Artix package build and per-init install/enable/start/stop/directory checks
  for OpenRC, runit, s6/s6-rc and dinit;
- Fedora RPM/Atomic/bootc and SELinux enforcing runs, plus Homebrew formula
  style/install/test/bottle checks;
- OpenBSD port `pkg_add`, rc.d and pledge/unveil validation;
- `systemctl`, `rc-service`, `sv`, `s6-svc`/`s6-rc`, `dinitctl`, `herd`,
  `service`/`update-rc.d` and `rcctl` start/stop/reload checks including the
  660-second stop budget and clean-exit/restart behavior.

No readiness protocol (`sd_notify`/equivalent), full privilege separation or
full service sandboxing is claimed by any of these definitions. The core
still owns transport sockets and most persistence; only the optional log
worker and opt-in storage/network/signer/reseed roles are separated where
documented. See [Privilege separation](../security/privilege-separation.md).

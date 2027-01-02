<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/INIT-SYSTEMS.

Documents distribution selection of the native init-system definitions and
the pending validation status without duplicating the service matrix.
-->

# Init systems and distribution selection

This page maps distributions and packaging formats to the native service
definitions installed from `contrib/`. For signals, the
660-second stop budget, exit codes, account/path defaults, manager
supervision and readiness limits, see
[Service management](../service-management.md). Manual
run `51612650351` on `79cf34a95` passed the service-contract and
`service-install-matrix` jobs for all selectable managers, and
`51612639313` passed historical Arch/Artix package installation and static
init-asset checks (its helper did not enforce namcap errors or the split
package set). Read the current status labels as follows.

- **Implemented / static** means the service definition is present.
- **Pending CI compilation** means a fresh package build is needed.
- **Pending CI tests** means service behavior still needs verification.

The Homebrew run used the published v4.1.0 source archive. Its results
remain historical evidence in the
[4.1.0 readiness register](../release/4.1.0-readiness.md).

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

Use a single active manager for `i2pd`. Debian derivatives ship a SysV
fallback alongside the systemd unit and use standard debhelper actions
subject to local start policy. Other packages follow the manager and
preset policy listed below. Confirm installed paths in the package
manifest. The Linux definitions normally use `/usr/bin/i2pd`, `/etc/i2pd`,
`/var/lib/i2pd`, `/run/i2pd`, `/var/log/i2pd` and
`/usr/share/i2pd/certificates`. The TUI, mail and IRC programs are
[interactive applications](../service-management.md#interactive-applications).
Keep them out of the service definitions.

## Distribution selection

| Distribution or packaging | Init system and selection | Installed definition/layout | Notes and pending evidence |
|---|---|---|---|
| Debian (common `debian/`) | systemd default; SysV compatibility script also packaged | Package builds with `I2PD_SERVICE_MANAGER=none`; debhelper installs `i2pd.service` (with standard `dh_installsystemd` snippets), `/etc/init.d/i2pd` and `/etc/default/i2pd`, plus direct sysusers/tmpfiles policy | The 4.3.0 packaging run `53075788053` passed container/package checks and the Debian-derivatives run `53075190207` passed the Debian stable revision upgrade on `089cd1795`; historical run `52054832981` recorded `4.2.0-1`. Live systemd/SysV service start remains pending. Only one manager should own the service. |
| Devuan | SysVinit default; systemd unit inert | Same common package: `/etc/init.d/i2pd` and `/etc/default/i2pd`; no `systemd` package required at runtime | SysV `start`/`stop`/`restart`/`reload` require root because `/run/i2pd` is created on root start. Devuan runit uses `update-service --add /etc/sv/i2pd` (or `/etc/service`/`/etc/runit/runsvdir/default`), not `/var/service`; Devuan packages can select OpenRC/runit/dinit with matching `I2PD_SERVICE_DIR` values. OpenRC can run an LSB script through compatibility, but enable one definition only. The 4.3.0 Debian-derivatives run `53075190207` on `089cd1795` passed Devuan container install/autopkgtest/smoke checks (historical run `51612707008`); booted SysV service start remains pending. |
| Ubuntu | systemd default | Same common Debian package and systemd/SysV paths | Ubuntu 24.04, 26.04 and 26.10 passed container build/install/remove/purge in the 4.3.0 run `53075190207` on `089cd1795` (historical `51612707008`); no PPA or Ubuntu-specific service change; live service start/upgrade lifecycle remain pending. |
| Fedora 44/45/Rawhide | systemd | `I2PD_SERVICE_MANAGER=systemd`; `i2pd.service`, `/usr/lib/sysusers.d/i2pd.conf` and `/usr/lib/tmpfiles.d/i2pd.conf` in the `i2pd` package | Declarative account/directory policy, no `/var` payload, no automatic enable/start on install; SELinux policy is the separate `i2pd-selinux` package. The 4.3.0 Fedora run `53075895259` on `089cd1795` passed RPM builds, Mock and SELinux policy compile (historical `51612645099`); VM install/service/enforcing remain pending; see [Fedora RPM packages](FEDORA.md). |
| Fedora Atomic / bootc | systemd | Same RPM set baked into the image or layered with `rpm-ostree` | Unit stays inactive unless the image/administrator enables it; `/etc/i2pd` is mutable configuration and `/var/lib/i2pd` persists. Bootc/rpm-ostree VM validation remains pending; see [Fedora Atomic and bootc](FEDORA-ATOMIC.md). |
| Arch Linux | systemd | Native Arch package installs the systemd unit and declarative snippets; CMake `-DI2PD_SERVICE_MANAGER=systemd` | Package must not auto-enable/start the service. The 4.3.0 Arch/Artix run `53075127925` on `089cd1795` passed makepkg/pacman install/reinstall/upgrade/remove and static unit checks with the strict helper; historical run `51612639313` on `79cf34a95` did not enforce namcap errors. Live systemd start and clean-chroot remain pending; see [Arch Linux packages](ARCH.md). |
| Artix Linux (OpenRC) | OpenRC | CMake `-DI2PD_SERVICE_MANAGER=openrc` installs `/etc/init.d/i2pd` and `/etc/conf.d/i2pd`; the in-tree Artix base recipe uses `none` and `openi2pd-openrc` installs the adapted files | OpenRC stops with `SIGTERM` by default and accepts `stopsig="SIGINT"` for the graceful drain; both map to a 660 s `retry` budget and the script unsets `stopsig`. Package creates the account/directories or uses a compatible policy; no automatic start. |
| Artix Linux (runit) | runit | CMake `-DI2PD_SERVICE_MANAGER=runit -DI2PD_SERVICE_DIR=/etc/runit/sv` installs `/etc/runit/sv/i2pd/`; `openi2pd-runit` installs the same tree | Link into the active runsvdir (`/run/runit/service/i2pd` or `/etc/runit/runsvdir/default/i2pd`). The service has no `down-signal`/timeout; `SIGINT` manual drain is documented in [Service management](../service-management.md#runit). |
| Artix Linux (s6/s6-rc) | s6-rc source tree under `/etc/s6/sv` | CMake `-DI2PD_SERVICE_MANAGER=s6-rc -DI2PD_SERVICE_DIR=/etc/s6/sv -DI2PD_S6RC_BASE_DEPENDENCY=OFF` installs `/etc/s6/sv/i2pd/`; `openi2pd-s6` installs that source tree | Use Artix `s6-base` tooling or `s6-rc-compile` with local source directories; do not point `s6-svscan` at the source tree. Plain `s6` is the generic `/etc/s6/service/i2pd` layout, not the Artix source directory. |
| Artix Linux (dinit) | dinit | CMake `-DI2PD_SERVICE_MANAGER=dinit` installs `/etc/dinit.d/i2pd`; `openi2pd-dinit` installs the descriptor separately | Minimum dinit 0.19 (`openi2pd-dinit` declares `dinit>=0.19`); `dinitctl enable i2pd` and `dinitctl start i2pd`; Artix ordering uses `local.target`/`network.target`/`login.target`. Pre-create the `0700` directories and account; dinit has no per-service umask. No automatic start. |
| Homebrew on Linux | user systemd instance via `brew services` | Formula builds source with CMake; user unit lives under the installing user, not a system `i2pd` account | Do not run `brew services` with sudo; prefix paths stay below `$(brew --prefix)`, and the formula service declares a 660-second stop timeout. The user unit does not carry the packaged `KillSignal=SIGINT`/`KillMode=mixed` hardening, so `brew services stop` normally uses `SIGTERM` rather than the guaranteed transit-drain path. No system user, sysusers/tmpfiles, or SELinux/AppArmor policy. See [Homebrew on Linux](HOMEBREW.md). |
| OpenBSD | rc.d (`contrib/openbsd/i2pd.rc`) | Not selected by `I2PD_SERVICE_MANAGER`; installed as `/etc/rc.d/i2pd` by the port with `/var/i2pd` and `_i2pd` login class | `rcctl enable/start/stop/check/reload`, `rc_stop_signal=INT`, `daemon_timeout=660`, `--foreground --service`, syslog. `pkg_add`, pledge/unveil and rcctl validation remain pending; see [OpenBSD validation](../security/openbsd-validation.md). |
| Gentoo Linux | OpenRC default; systemd via `USE=systemd`, selected through the CMake `Service` component | `contrib/gentoo` ebuild passes `-DI2PD_SERVICE_MANAGER=openrc` by default (`/etc/init.d/i2pd` and `/etc/conf.d/i2pd`) or `systemd` when the USE flag is enabled (`i2pd.service` plus `i2pd.conf` sysusers/tmpfiles); `KEYWORDS=""`, `!net-vpn/i2pd` blocker and acct packages; install does not enable/start | **Implemented / static**, **Pending CI compilation** and **Pending CI tests**; no Manifest/checksum is checked in; ebuild/Manifest/emerge, account packages, both manager selections and stop budget remain pending; see [Gentoo Linux](GENTOO.md). |
| Nix / NixOS | systemd via `services.openi2pd` module; disabled by default | `contrib/nix/nixos-module.nix` creates `systemd.services.i2pd` (`i2pd.service`), `User=i2pd`/`Group=i2pd`, foreground `--service --foreground`, `KillSignal=SIGINT`, `KillMode=mixed`, `TimeoutStopSec=660`, `OPENI2PD_RESTART=systemd-v1` with exit status `75`, restart limits and compatible hardening, `StateDirectory`/`RuntimeDirectory`/`LogsDirectory` `0700`; package installs no `/etc` or `/var`; no readiness protocol | **Implemented / static**, **Pending CI compilation** and **Pending CI tests**; NixOS module evaluation, `nixos-rebuild`, service start/stop, TUI restart, hardening and upgrade remain pending; see [Nix and NixOS](NIX.md). |
| GNU Guix | GNU Shepherd through `openi2pd-service-type` | `contrib/guix/openi2pd-service.scm` extends `shepherd-root-service-type`, provisions `i2pd`, creates the `i2pd` user/group and `0700` data/run/log directories, uses `/etc/i2pd` configuration paths and foreground `--service`, and stops with `make-kill-destructor SIGINT` and `#:grace-period 660`; service is not enabled until explicitly declared | **Implemented / static**, **Pending CI compilation** and **Pending CI tests**; Guix System reconfigure/boot and Shepherd runtime remain pending; the Shepherd stop signals the process group, not only the main PID; see [GNU Guix](GUIX.md). |
| Windows | Windows service adapter or manual start; installer does not register or start a service | Release ZIP/Inno Setup stages `i2pd.exe`, `i2pd-tui.exe`, native tools, runtime DLLs/licenses and `openi2pd.chm`; `%APPDATA%\i2pd` configuration is preserved; no `i2pdctl`/Perl runtime; `i2pd-tui` is a client, not a service | The packaging contract is **Implemented / static**, **Pending CI compilation** and **Pending CI tests**; no installer build, upgrade/uninstall, service or AppContainer lane exists for the current tree; historical 4.1.0 artifacts remain separate evidence; see [Windows packaging](WINDOWS.md). |
| FreeBSD | Experimental rc.d template | The development build has two Capsicum storage roles. The local script uses `/usr/local` and the dedicated `i2pd` account. | **Blocked** for release. See [FreeBSD status](FREEBSD.md). |
| NetBSD | Experimental rc.d template | Keep the helper and binary under `/usr/pkg`. Requests for unavailable worker isolation fail. | **Blocked** for release. See [NetBSD status](NETBSD.md). |
| macOS | Disabled LaunchDaemon template | The Darwin development build has no launchd installer or worker sandbox. Homebrew remains Linux-only. | **Blocked** for release. See [macOS status](MACOS.md). |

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

`tests/check-services.cmake` is a compile-free source contract; it does not
start a service or inspect a live process. Manual run `51612650351` on
`79cf34a95` passed the service-install matrix for all selectable managers
including dinit and rejected the unselected Upstart sample. Run
`51612639313` passed historical Arch/Artix package install/reinstall/upgrade/
remove and static init-asset checks for OpenRC, runit, s6/s6-rc and dinit;
historical runs `51612707008` and `51612645099` covered Debian/Devuan/Ubuntu
and Fedora RPM/Mock/SELinux compilation. On the 4.3.0 commit `089cd1795`,
Arch/Artix run `53075127925`, Debian-derivatives run `53075190207`, Fedora run
`53075895259`, packaging/service run `53075788053` and Homebrew run
`53075064470` passed the automated lanes; post-publication metadata
validation passed on `4aed8768c` in packaging-metadata `53098103552`,
Homebrew `53098398827`, Arch/Artix `53098420079` and Fedora
`53098443070`. The published 4.3.1 release passed the corresponding
exact-SHA packaging and service campaign (runs `53281656244`, `53281865452`,
`53281992091`, `53281690959`, `53282228479` and `53283040268`), and the
post-publication recipe validation on `942358557` passed Arch/Artix
`53321324171` and Fedora `53303921190` (optional VM/clean-chroot skipped);
the [4.3.1 release record](../releases/4.3.1.md#release-evidence) links the
final evidence. Remaining checks include

- live `systemctl`, `rc-service`, `sv`, `s6-svc`/`s6-rc`, `dinitctl`, `herd`,
  `service`/`update-rc.d`, `rcctl`, Gentoo `openrc`/systemd, NixOS
  `systemd`, GNU Guix Shepherd and Windows service/installer start/stop/reload
  checks including the 660-second stop budget and clean-exit/restart
  behavior; ebuild/Manifest generation, NixOS evaluation and Guix System
  boot remain pending;
- Debian/Devuan/Ubuntu booted service execution, AppArmor/SELinux enforcing,
  Fedora Cloud/Atomic/bootc VM install and upgrade, clean-chroot/piuparts and
  opted-in Ubuntu upgrade lanes;
- OpenBSD port `pkg_add`, rc.d and pledge/unveil validation;
- Gentoo ebuild/Manifest/emerge and account/service validation, Nix/NixOS
  package/module validation, GNU Guix package/service validation, Windows
  installer/upgrade/service validation and native builds and service
  lifecycles on FreeBSD, NetBSD and macOS
- published bottle/package artifacts (none are published).

No readiness protocol (`sd_notify`/equivalent), full privilege separation or
full service sandboxing is claimed by any of these definitions. The core
still owns transport sockets and most persistence; only the optional log
worker and opt-in storage/network/signer/reseed roles are separated where
documented. See [Privilege separation](../security/privilege-separation.md).

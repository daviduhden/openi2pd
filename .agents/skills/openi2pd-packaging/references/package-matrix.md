<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd package and service matrix.
-->
# Package and service matrix

Use with `SKILL.md`. This is a static inventory; package/service execution is
manual GitHub Actions CI only. All multi-distribution packaging is
Implemented / static, Pending CI compilation and Pending CI tests unless a
specific exact-SHA run is cited; the published 4.1.0 artifacts are historical
validated evidence. OpenI2Pd 4.3.1 is the latest published release from tag
`v4.3.1` on `ee73c813d`; Arch/Artix, Fedora, Debian derivatives, packaging
and Homebrew automated lanes passed on that commit, post-publication
metadata write `53299564819` was applied in `a60879e25`; post-publication
recipe/formula/tap validation passed under `VALIDATION-4542` on `942358557`
and tap commit `4337827`. The 4.3.0 release remains immutable historical
evidence.

## Package surfaces

| Surface | Files | Notes |
|---|---|---|
| Debian/Devuan/Ubuntu source package | `debian/` | common published package revision `4.3.1-1` (4.3.1 exact-SHA and post-publication validation recorded; 4.3.0 remains historical); debhelper-compat 13; `3.0 (quilt)` non-native with `Files-Excluded: debian`; `i2pd` + `i2pd-tui`; `I2PD_SERVICE_MANAGER=none`; direct static sysusers/tmpfiles install (no `dh_installsysusers --no-scripts`/`dh_installtmpfiles`); standard `dh_installsystemd` snippets; `dpkg-statoverride` guards; collision-safe preinst certificate move; nonrecursive purge preserving admin `/etc/i2pd` files; SysV fallback for Devuan; Ubuntu `.ddeb` debug symbols |
| Static Debian bundle | `contrib/static/debian/`, `contrib/static/package.sh` | separate manifests; `3.0 (native)`; `Recommends: ca-certificates, logrotate`; bundled notices/copyright; `SOURCE_DATE_EPOCH`-aware changelog date; may omit AppArmor/SELinux (pending decision) |
| AppArmor | `contrib/apparmor/usr.bin.i2pd`, `contrib/apparmor/usr.bin.i2pd-tui`, `docker-i2pd` | router/TUI profiles and container sample; `dh_apparmor` router/TUI loads; optional `apparmor`; anchored `mixr`, narrow ancestor dirs, `ssl_certs`, `/var/lib/i2pd/ rwk`, owner-scoped TUI `~/.i2pd` config/socket (no arbitrary home import/export), container `/home/i2pd/data/ rw` + ancestor reads, comment-stripped complain/unconfined/permissive/dontaudit rejection |
| Arch Linux | `contrib/arch/openi2pd/`, `contrib/arch/openi2pd-git/` | `PKGBUILD`/`.SRCINFO`/README; CMake/Ninja; systemd/sysusers/tmpfiles; split payload; `openi2pd` names conflict/provide upstream `i2pd`; doc package preserves NOTICE/LICENSE; official container `NoExtract` for docs/man/info checked via package ownership; no AUR/repo publication |
| Artix Linux | `contrib/artix/openi2pd/`, `contrib/artix/openi2pd-git/`, `contrib/artix/openi2pd-{openrc,runit,s6,dinit}/` | no mandatory systemd/libsystemd; official `esysusers`/`etmpfiles` dependencies (verified in Artix repo); dinit 0.19; OpenRC/runit/s6/dinit variants; Artix conventions `/etc/init.d`+`/etc/conf.d`, `/etc/runit/sv`, `/etc/s6/sv`, `/etc/dinit.d`; official container `NoExtract` for docs/man/info checked via package ownership; no repo publication |
| Pacman contract | all `contrib/arch`/`contrib/artix` `PKGBUILD`/`.SRCINFO` | `tools/scripts/update-packaging-metadata.pl` validates/updates version, source URL/checksum, `.SRCINFO` including versioned `depends`/`provides`; `pkgrel`/epoch policy; `backup=()`/`.pacnew`/`.pacsave`; no publication |
| RPM | `contrib/rpm/i2pd.spec`, `i2pd-git.spec`, `i2pd.rpmlintrc`, `source.sha256`, `README.md` | Fedora 44/45/Rawhide + Atomic; subpackages `i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd-selinux`, `i2pd-doc`; `%cmake`/Ninja; sysusers/tmpfiles as `i2pd.conf`; `%check` temporary `OPENSSL_CONF` enabling `rh-allow-sha1-signatures = yes` for legacy DSA-SHA1 fixtures; source digest verified relative to `%{SOURCE0}`; rpmlint technical-name/logrotate filters; SELinux policy with `Requires(postun)`, preserved module-install failure status, non-destructive `bzip2 -c`, pinned port-label equivalence; check both manifest filename and digest before unpacking; no `/var` payload/ghost or `/usr/etc`; Mock timeout/log capture |
| SELinux | `contrib/selinux/openi2pd.{te,if,fc}`, `README.md` | targeted policy; core/worker/TUI domains; per-service port types and five booleans; worker `/proc/self/attr/exec` transitions; `openi2pd_core_state_writes=false` retains always-on lock/pidfile/TUI-socket authority statically but awaits enforcing validation; custom labels/ports via `semanage`; Fedora base `kerberos_port_t`/`jboss_management_port_t` exception and bootc label limitation documented |
| Homebrew | `contrib/homebrew/Formula/openi2pd.rb`, `README.md` | Linux-only tap `daviduhden/homebrew-openi2pd`; release source SHA-256; canonical `etc/i2pd`/`share/i2pd`/`var/lib/i2pd` paths only; `--tap-formula` metadata check; `brew services`; `deny_network_access!`; no macOS/bottles yet; seven historical style offenses corrected; post-publication validation run `53302644514` on `942358557` passed both architectures and tap run `53302665808` on `4337827` passed |
| Gentoo/Portage template | `contrib/gentoo/` (`metadata/layout.conf`, `profiles/repo_name`, `net-vpn/openi2pd/{metadata.xml,openi2pd-4.3.1.ebuild}`, `acct-{group,user}/i2pd/`) | Local unpublished overlay template; EAPI 8, CMake/Ninja, `KEYWORDS=""`, `IUSE="systemd"`, OpenRC default or systemd through one `I2PD_SERVICE_MANAGER`, `!net-vpn/i2pd`; no Manifest/checksum; host `emerge`/`pkgcheck` validation pending |
| Nix/NixOS templates | `contrib/nix/openi2pd.nix`, `contrib/nix/nixos-module.nix`, `README.md` | Local-source package and disabled-by-default `services.openi2pd` module; preserves `i2pd.service`, `i2pd` account/paths, `Type=exec`, `KillMode=mixed`, 660 s stop, `0700` state/runtime/log dirs; sets canonical `OPENI2PD_RESTART=systemd-v1`, exit status `75`, restart limits and compatible hardening (`RestrictAddressFamilies`, `ProtectKernelLogs`, `MemoryDenyWriteExecute`, namespace/clock/hostname/module/CGroup/SUID/realtime locks, empty capability set); omits `PrivateDevices` and `SystemCallFilter`; no fetcher/hash/lockfile or `/etc`/`/var` ownership; host evaluation/VM validation pending |
| GNU Guix templates | `contrib/guix/openi2pd.scm`, `contrib/guix/openi2pd-service.scm`, `README.md` | `cmake-build-system` + explicit `-GNinja`, local-file source, no base32 origin/lockfile; Shepherd service preserves `i2pd` identity/paths, `SIGINT`/660 s grace with documented process-group caveat, no `/etc`/`/var` package ownership; host `guix build`/`guix system` validation pending |
| Windows packaging contract | `docs/packaging/WINDOWS.md`, `build/windows-runtime.sh`, `build/build_mingw.cmd`, `build/win_installer.iss`, `build/windows-manual/` | Maintained Windows 10+ x86_64 ZIP/Inno Setup contract; required compiled `openi2pd.chm`; runtime licence staging with `PACKAGES`/`SHA256SUMS`; `%APPDATA%\i2pd` preservation via `uninsneveruninstall`; no runtime downloads or `i2pdctl` in helper/installer; installer/upgrade validation pending |
| Experimental Unix ports | `docs/packaging/{FREEBSD,NETBSD,MACOS}.md`, `build/cmake/UnixPort.cmake`, `contrib/{freebsd,netbsd,macos,rc.d}` | Require `I2PD_EXPERIMENTAL_UNIX`, linked probes, `I2PD_SERVICE_MANAGER=none` and native build evidence. Check the uninstalled templates with `tests/check-unix-services.cmake` and separate native account, process and path trials. No production package or bottle claim. |
| Static build | `contrib/static/package.sh`, `contrib/static/build-musl.sh`, `contrib/static/i2pd.spec` | no runtime downloads; sysusers/tmpfiles and standard systemd macros; spec `Requires: logrotate` and `Recommends: ca-certificates`; Alpine/package pinning and reproducibility gaps open |
| Docker | `contrib/docker/` | non-root `i2pd` group/account, `0700` `/home/i2pd/data`, root-owned read-only config, `umask 077`/`chdir` entrypoint; no TUI/HTTP console; runtime validation pending |
| OpenBSD | `contrib/openbsd/`, `contrib/openbsd/port/` | rc.d, login class, config, port/PLIST template; `share/examples/var/i2pd/subscriptions.txt` root-owned read-only; `/var/i2pd` `0700` `_i2pd` state authority; pending `pkg_create`/`pkg_add` |
| Man pages | `man/i2pd.1`, `i2pdctl.1`, `i2pd-tui.1`, `openi2pd-tools.1` | installed by manifests/components |
| Desktop/metadata | `contrib/openi2pd.desktop`, `Win32/Resource.*` | identity only |

## Service managers

| Manager | Files | Install selection |
|---|---|---|
| systemd | `contrib/i2pd.service`, `contrib/sysusers.d/i2pd.conf`, `contrib/tmpfiles.d/i2pd.conf`, `debian/i2pd.tmpfiles` | `systemd`; Debian installs its own tmpfiles; installed basenames are `i2pd.conf` |
| OpenRC | `contrib/openrc/i2pd.openrc`, `contrib/openrc/conf.d/i2pd` | `openrc`; Devuan/Artix paths `/etc/init.d`+`/etc/conf.d` |
| runit | `contrib/runit/i2pd/` | `runit`; Devuan `update-service --add /etc/sv/i2pd` (`/etc/service`/`/etc/runit/runsvdir/default`); Artix `/etc/runit/sv` |
| s6 | `contrib/s6/i2pd/` | `s6`; Artix `/etc/s6/sv` |
| s6-rc | `contrib/s6-rc/source/i2pd/` | `s6-rc` |
| GNU Shepherd | `contrib/shepherd/i2pd.scm` | `shepherd` |
| SysVinit | `contrib/sysvinit/i2pd` | `sysvinit`; Debian/Devuan `/etc/init.d/i2pd` + `/etc/default/i2pd` |
| Upstart/dinit | `contrib/upstart/`, `contrib/dinit/` | Upstart remains an uninstalled sample; CMake installs `dinit` (minimum 0.19) via `I2PD_SERVICE_MANAGER=dinit`; Artix `openi2pd-dinit` supplies the separate package descriptor |

Exactly one manager/init variant per package. `none` installs no service. The
TUI is never a service. No definition may start a second router instance or
auto-start on package installation.

## Documentation and checker map

- `docs/packaging/README.md` — index, status legend, source map, preserved
  identifiers and checkers.
- `docs/packaging/DEBIAN.md`, `DEVUAN.md`, `UBUNTU.md` — common `debian/`,
  Devuan SysV/non-systemd caveats, Ubuntu LTS/toolchain/`.ddeb`/repository
  limits.
- `docs/packaging/APPARMOR.md` — router/TUI path model, worker re-exec
  limitation, local includes, container sample and enforcing limits.
- `docs/packaging/ARCH.md`, `ARTIX.md`, `PACMAN.md` — Arch/Artix recipes,
  init variants and PKGBUILD/.SRCINFO/pacman contract.
- `docs/packaging/FEDORA.md`, `FEDORA-ATOMIC.md`, `SELINUX.md`,
  `HOMEBREW.md` — Fedora/Atomic/SELinux/Homebrew details and historical
  failures.
- `docs/packaging/GENTOO.md`, `NIX.md`, `GUIX.md` — local template
  contracts, preserved identities/paths, sensitive state and pending host
  validation.
- `docs/packaging/WINDOWS.md`, `FREEBSD.md`, `MACOS.md` — compiled CHM,
  runtime-licence/`%APPDATA%` contract and blocked portability records.
- `docs/packaging/REPRODUCIBILITY.md` — source vs binary reproducibility,
  pinning and required `diffoscope` evidence.
- `docs/packaging/COMPATIBILITY.md` — required status matrix and evidence
  gaps.
- `docs/packaging/INIT-SYSTEMS.md` — cross-linked init-system reference
  (owned by the init/service documentation workstream).
- Checkers: `tests/check-packaging.cmake`, `check-services.cmake`,
  `check-selinux-policy.cmake`, `check-build-system.cmake`,
  `check-legal-metadata.cmake`, `update-packaging-metadata.pl --check`,
  `scripts/packaging/check-packaging-inventory.pl`,
  `tools/tests/packaging-inventory.t`, `update-packaging-metadata.t`,
  `tools/scripts/check-workflows.pl`, `check-doc-links.pl`,
  `check-doc-nav.pl`; `packaging.yml`, `validation.yml` and the manual
  packaging workflows invoke them without compiling.

## Paths and identity

Preserve:

- display name: use exact `OpenI2Pd` in current visible labels, localized
  desktop/Windows strings, store metadata, man-page visible prose and
  documentation; technical package/file/ID names below and `OPENI2PD_*`
  variables keep existing spelling; never global-replace lowercase
  `openi2pd`; historical records retain original spelling; supplied vector
  wordmark/logo artwork and `logo-original.png` remain unchanged;
- binaries: `i2pd`, `i2pd-tui`, native tools and `i2pdctl`;
- config: `/etc/i2pd/i2pd.conf`, `tunnels.conf`; `/etc/default/i2pd` for
  SysV; Homebrew prefix `etc/i2pd`;
- data: `/var/lib/i2pd` on Linux, `/var/i2pd` on OpenBSD;
- runtime/pid/log: `/run/i2pd`, `/var/log/i2pd` (Homebrew prefix `var`);
- certificates/shared data: `/usr/share/i2pd`;
- unprivileged `i2pd` user/group and service names `i2pd.service`/`i2pd`;
- journal filter `SyslogIdentifier=open-i2pd`.

`/etc/i2pd/subscriptions.txt` is a packaged sample; the live path is under
the data directory (`DataDirPath`/`addressbook.subscriptions`). Never
introduce `/etc/openi2pd`, `/var/lib/openi2pd` or `/var/log/openi2pd`
without a separate migration. A path change requires migration,
compatibility symlinks/dual-read and tests.

## Validation

- Debian optional clients require `pkg.i2pd.mail` or `pkg.i2pd.irc`.
  `pkg.i2pd.otr` needs IRC. `pkg.i2pd.openpgp` needs mail. For the latter
  compare the actual Debian package revision to `1.24.2-3+deb13u1` for
  the supported trixie security series or `2.3.1-1` for 2.x. Check
  `libgpgme11t64` and `libgpgme45` separately. Confirm amd64 or arm64,
  parsed native dependency and the GnuPG engine constraint. Follow
  [profile selection](../../../../docs/packaging/DEBIAN.md#optional-build-profiles).
- Debian/Devuan/Ubuntu: `dpkg-buildpackage`, lintian, autopkgtest, `dpkg -L`,
  conffile and upgrade/remove/purge, Devuan SysV/Excalibur and Ubuntu
  universe/`.ddeb` checks. Runs `51612650351` and `51612707008` on
  `79cf34a95` passed the default Debian/Devuan/Ubuntu container lanes,
  autopkgtest and Debian stable upgrade lifecycle; booted service starts,
  AppArmor enforcing, Ubuntu upgrade lifecycle and host piuparts remain
  pending. The common DEP-8 control resolves the `systemd | sysvinit-core`
  alternative and static sysusers/tmpfiles are installed directly; no
  PPA/repository.
- Arch/Artix: `makepkg`, namcap, clean chroot/VM, pacman install/upgrade/
  removal, `.pacnew`/`.pacsave`, per-init service start/stop; no AUR/repo.
  Run `51612639313` on `79cf34a95` passed all ten stable/git rows through
  makepkg/namcap/`.SRCINFO`/pacman lifecycle and static init checks; opt-in
  clean-chroot and booted init starts remain pending.
- Fedora: manual `rpmbuild`/`rpmlint`/Mock lanes, payload/config/scriptlet
  assertions, dnf install/upgrade/remove in a Fedora VM, SELinux enforcing
  and `ausearch` AVC checks, and a real bootc/rpm-ostree multi-deployment
  VM; container-only builds do not validate SELinux enforcing/immutable host.
  Run `51612645099` on `79cf34a95` passed Fedora 44/45/Rawhide RPM builds,
  211 selected `%check` tests (203 passed + 8 capability skips; no clean-group rerun), rpmlint, Mock and SELinux policy compile; opt-in VM/
  bootc and enforcing checks remain pending.
- SELinux policy compile via Fedora devel Makefile; `semodule -l`,
  label/port/boolean inspection, custom `semanage fcontext`/`restorecon` and
  `semanage port`, lock/TUI-socket write check with
  `openi2pd_core_state_writes=false`; no permissive/`dontaudit` workarounds.
  Compilation passed in `51612645099`; enforcing validation still pending.
- AppArmor: `apparmor_parser -Q -T` syntax (router, TUI and container),
  anchored/brace/comment-stripped static contracts plus enforcing kernel
  load, service/worker/TUI path exercise and audit checks; no
  complain/unconfined/permissive/dontaudit. Parsing/static checks passed in
  `51612724948`/`51612650351`; enforcing remains pending.
- Homebrew on Linux: manual `brew style`, `brew audit --strict --online`,
  `brew install --build-from-source`, `brew test`, `brew linkage --test`,
  `brew services info`, and optional bottle artifacts; macOS unsupported.
  Run `51614061005` on `79cf34a95` passed x86_64 and arm64 source
  validation; service execution and bottles remain unvalidated.
- systemd: `systemd-analyze verify`; start/stop/restart/status/reload.
- OpenRC/runit/s6/s6-rc/Shepherd/SysV/dinit: start/stop/restart/status/
  reload in manual CI/VM; exact stop budgets and signal/shutdown ordering.
  Service-install matrix (`51612650351`) and Arch/Artix static init checks
  (`51612639313`) passed; live manager starts remain pending.
- OpenBSD: rc.d lifecycle, pidfile, sandbox paths, TUI/log worker, and the
  external `port/` merge template (`PLIST`, `@rcscript`, `@sample`). Native
  build/tests passed in `51612678445`; port `pkg_add`/rc.d remains pending.
- Reproducibility: source `git archive`+`gzip -n` comparison and checksum;
  Debian binary/source two-build `diffoscope` comparison passed in
  `51612724948` on `79cf34a95`; RPM/static musl/container/Arch formats still
  lack two-build evidence.
- No TUI unit/init script; no duplicate daemon; no service auto-start on
  install; helpers may enable it without creating a second action.
- Gentoo/Nix/NixOS/Guix: check overlay metadata, account packages, version
  parity, one-service selection, no Manifest/distinfo/lockfile/fetch
  hash/checksum, no `/etc`/`/var` package ownership and disabled-by-default
  service modules through `scripts/packaging/check-packaging-inventory.pl`
  and `tools/tests/packaging-inventory.t`; then require host `emerge`/
  `pkgcheck`, `nix-build`/`nixos-rebuild` or `guix build`/`guix system`
  validation in manual CI. None of these lanes has run.
- Windows: check the compiled `openi2pd.chm` input, runtime-licence
  `PACKAGES`/`SHA256SUMS`, `uninsneveruninstall` `%APPDATA%` preservation,
  no `i2pdctl` in helper/installer and no runtime download; manual installer
  build/upgrade/uninstall and desktop launch checks remain pending.
- Keep license/copyright/NEWS/changelog provenance; static packages may
  omit AppArmor/SELinux policy pending decision.

All dynamic checks are pending unless the packaging/manual CI run actually
passes; historical run outcomes are recorded in `.agents/audits/ci.md` and
`.agents/audits/build-regressions/BUILD-REGRESSIONS.md` and never validate local changes.

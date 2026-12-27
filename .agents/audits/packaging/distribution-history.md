<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: historical package validation.

Tracks per-distribution packaging, security, build, install, runtime
and update compatibility with explicit static/pending statuses.
-->

# Packaging evidence through 2d41b35c2

Historical snapshot. Each claim belongs to its named revision.
Use the [public matrix](../../../docs/packaging/COMPATIBILITY.md) for current scope.

## Fedora and Atomic/bootc

`contrib/rpm/` contains the stable and rolling specs with the
`i2pd`/`i2pd-tui`/`i2pd-tools`/`i2pd-selinux`/`i2pd-doc` split. Historical
manual run `51415543068` reported a missing RPM `pkgconfig(systemd)`
build dependency, a SELinux `portcon` module compile error, a Mock rebuild
timeout/exit 137, and missing KVM for the Fedora Atomic VM validation lane;
the Fedora Cloud VM was not independently validated because the build lanes
failed first. Those findings are statically addressed in the tree (explicit
`pkgconfig(systemd)`/`systemd-devel` BuildRequires, tunable-safe direct
syslog rules in the policy source, Mock timeout/log capture and bootc image
digests are updated, and `%check` uses a test-only OpenSSL configuration
allowing SHA-1 signatures for legacy DSA-SHA1 fixtures under Fedora's default
crypto policy). Manual run `51612645099` on `79cf34a95` subsequently passed
Fedora 44/45/Rawhide RPM builds, 211 selected `%check` tests (203 passed, 8 skipped), rpmlint, Mock and
SELinux policy compilation; the opt-in Cloud/Atomic VM jobs were skipped, so
VM installation, service execution and SELinux enforcing remain pending.
The published v4.1.0 source asset predates the SELinux packaging files; the
stable spec now fails clearly on that archive, and pre-release CI supplies a
deterministic current-commit archive instead of inventing a new digest. The
Fedora SELinux enforcing VM, service lifecycle and upgrade checks remain
**Pending CI**; bootc/rpm-ostree rollback is **Blocked** on the hosted runner
without KVM and its single-boot helper does not validate rpm-ostree
layering/rollback. See [Fedora RPM packages](../../../docs/packaging/FEDORA.md) and
[Fedora Atomic and bootc](../../../docs/packaging/FEDORA-ATOMIC.md). No Fedora repository or COPR
is published.

## Debian, Devuan and Ubuntu

All three use `debian/` and the `i2pd`/`i2pd-tui` split. The common
package targets Debian 13 Trixie, Debian testing/unstable, Devuan Excalibur
6, Ubuntu 24.04/26.04/26.10 and later compatible suites where the
C++23/CMake/Boost floors are met. Bookworm and Daedalus default GCC 12
(and Daedalus Boost 1.74 without compiled `libboost-json-dev`/`libboost-url-dev`)
do not meet the project's floors; a newer toolchain/Boost path is
unvalidated (`Blocked` for the default build). Static metadata for Devuan
Excalibur 6 lists debhelper 13.24.2, `init-system-helpers` 1.68, `adduser`
3.152, `systemd-standalone-sysusers` 257, `opensysusers` 0.7.3,
`dh-apparmor` 4.1, OpenRC 0.56 and runit 2.2.0. Devuan has no `systemd`
binary package; the common DEP-8 control now uses `systemd | sysvinit-core`,
`debian/rules` overrides `dh_installsysusers` to install the static sysusers
policy directly (no generated systemd dependency), installs tmpfiles
directly instead of calling `dh_installtmpfiles`, and lets
`dh_installsystemd` generate the standard systemd snippets. The Debian
release package revision is `4.2.0-1`. Devuan runit enablement uses
`update-service --add /etc/sv/i2pd` or the active
`/etc/service`/`/etc/runit/runsvdir/default` link, not `/var/service`; the
Debian package does not ship a native runit service, and OpenRC works via
the SysV/LSB compatibility path. Non-root SysV start on tmpfs `/run/i2pd`
needs a permission limitation fix/test. The prepared manual
`debian-derivatives.yml` workflow covers Debian stable/testing/unstable,
Devuan stable/testing/unstable (now requesting autopkgtest) and Ubuntu
24.04/26.04/26.10 container package build/install/reinstall/remove/purge
checks (with optional Debian/Ubuntu upgrade lifecycle and host piuparts); it
never starts the router service. Manual run `51612707008` on `79cf34a95`
passed Debian stable/testing/unstable, Devuan stable/testing/unstable and
Ubuntu 24.04/26.04/26.10 container build/install/reinstall/smoke/remove/purge
and autopkgtest checks plus the Debian stable upgrade lifecycle for that
historical metadata revision; Ubuntu upgrade lifecycle and host piuparts
were optional and skipped. Current Debian control/copyright/changelog/
Boost-floor/NEWS/policy-rc.d fixture corrections await a fresh manual run.
Service start and AppArmor enforcing remain **Pending CI**. Static Debian
and RPM packages may omit AppArmor/SELinux policy; adding security policy to
static packages is a pending design decision, not security parity.

`debian/tests/smoke` and the manual `packaging.yml` Debian job provide
lintian/autopkgtest/conffile/remove-purge checks; run `51612650351` on
`79cf34a95` passed the Debian package job. Deliberate accepted Lintian
diagnostics (`custom-compression-in-debian-rules` and
`newer-standards-version`) are classified in [Debian packages](../../../docs/packaging/DEBIAN.md)
without suppression. Both AppArmor profiles are
installed and conditionally loaded when the helper exists; enforcing
validation remains pending and static-package policy inclusion remains a
separate design decision. Ubuntu's archive may contain an upstream `i2pd`
package with the same name and paths; it is not an update path and conflicts
must be resolved before installing local packages. No Debian/Devuan/Ubuntu
repository or PPA is published. See [Debian packages](../../../docs/packaging/DEBIAN.md),
[Devuan packages](../../../docs/packaging/DEVUAN.md), [Ubuntu packages](../../../docs/packaging/UBUNTU.md) and
[AppArmor profiles](../../../docs/packaging/APPARMOR.md).

## Arch Linux and Artix Linux

The recipes use `openi2pd` package names with `provides`/`conflicts` for
the upstream `i2pd` package so pacman does not install both over the same
`/usr/bin/i2pd` and `/etc/i2pd` paths. Artix provides OpenRC, runit, s6 and
dinit variants and does not require systemd/libsystemd as PID 1; its base
package ships `sysusers.d`/`tmpfiles.d` as `/usr/lib/sysusers.d/i2pd.conf`
and `/usr/lib/tmpfiles.d/i2pd.conf` and depends on the official Artix
`esysusers` and `etmpfiles` packages (verified in the Artix package
repository). Artix conventions use `/etc/init.d` plus `/etc/conf.d`,
`/etc/runit/sv`, `/etc/s6/sv` and `/etc/dinit.d`; the Artix packages must
not silently enable a service during install. The `contrib/dinit` descriptor
and the Artix `openi2pd-dinit` PKGBUILD both require dinit 0.19. Arch and
Artix are rolling distributions; a package built against one repository
snapshot is not guaranteed against another. The prepared manual
`arch-artix.yml` workflow builds Arch and Artix OpenRC/runit/s6/dinit
containers, plus the Arch/Artix `openi2pd-git` recipe coverage, from a
deterministic archive, logs namcap diagnostics and exercises pacman
install/reinstall/upgrade/remove plus static init files; it never starts an
init system or service. Historical manual run `51612639313` on `79cf34a95` passed all
ten Arch/Artix stable/git rows, including makepkg, `.SRCINFO`,
install/reinstall, dotted-pkgrel upgrade, remove and static init checks;
its namcap step only logged output without enforcing `E:` diagnostics or
the exact package set. The current recipes add hicolor-icon-theme, disable
the implicit debug split and map build paths. Run `52054829482` passed strict
validation in all ten rows. Official container images set pacman `NoExtract` rules for
`/usr/share/doc`, `/usr/share/man` and `/usr/share/info`, so validation
checks those package-owned paths through pacman file lists and checks other
payload on disk. No AUR, official Arch repository or Artix repository
publication exists. The opt-in clean-chroot/VM boot, actual service
start/stop and booted rollback checks remain **Pending CI**. See
[Arch Linux packages](../../../docs/packaging/ARCH.md), [Artix Linux packages](../../../docs/packaging/ARTIX.md) and
[Pacman package contract](../../../docs/packaging/PACMAN.md).

## Homebrew on Linux, static packages and containers

Homebrew is Linux-only; macOS remains unsupported until upstream CMake
supports it. Historical manual run `51415543679` reported seven formula
style offenses that were corrected. Manual run `51614061005` on `79cf34a95`
passed style, strict online audit, source build/install, formula test,
linkage, services info and layout checks on both x86_64 and arm64 by
building the formula's published v4.1.0 release source archive, not the
current-tree source revision. ARM64 verification exited with status 132
again in `51821724284` after `51612713299`. See the
[Homebrew evidence requirements](../../../docs/packaging/HOMEBREW.md). Run `52099468814` passed
both Linux architectures with the 4.2.0 release archive. The
service is not started. The workflow validates the tap copy with
`--tap-formula` and requires canonical `etc/i2pd`, `share/i2pd` and
`var/lib/i2pd` paths; noncanonical `openi2pd` path spellings are rejected. `brew services` is a
user unit without dedicated `i2pd` account, sysusers/tmpfiles or
SELinux/AppArmor policy, and its stop path does not guarantee the packaged
`SIGKILL`/drain semantics. No bottles are published.
See [Homebrew on Linux](../../../docs/packaging/HOMEBREW.md).

The static musl Debian/RPM packages and the Alpine-based container image
are implemented statically. Manual run `51612650351` on `79cf34a95` built
and packaged the static musl artifacts and container image successfully.
The container image creates an `i2pd` group/account and a private `0700
/home/i2pd/data` volume, keeps the baked image configuration root-owned and
read-only, uses `umask 077` in the entrypoint and relies on the operator to
keep the data volume; container/package runtime execution and binary
reproducibility remain unvalidated. Static packages may not include
AppArmor/SELinux policy (pending
decision), and the static build's Alpine/package pinning gaps are
documented in [Reproducibility](../../../docs/packaging/REPRODUCIBILITY.md). See
[Installing openi2pd](../../../docs/user-guide/install.md) for local commands.

## OpenBSD

The OpenBSD port template under `contrib/openbsd/port/` is maintained
statically. The PLIST now keeps `share/examples/var/i2pd/subscriptions.txt`
root-owned and read-only, while the `_i2pd`-owned state directory is mode
`0700` and supplies write/atomic-replace authority for live runtime data.
The upstream `net/i2pd` port is a different package; no openi2pd port or
package archive is published. `pkg_create`, `pkg_add`, rc.d and pledge/unveil
validation remain **Pending CI**. See
[OpenBSD validation](../../../docs/security/openbsd-validation.md) and the
[OpenBSD port template](../../../contrib/openbsd/port/).

## Gentoo Linux, Nix/NixOS and GNU Guix templates

The Gentoo overlay template under `contrib/gentoo/` provides
`net-vpn/openi2pd` with `KEYWORDS=""`, a `!net-vpn/i2pd` blocker,
`acct-group/i2pd`/`acct-user/i2pd`, EAPI 8 with CMake/Ninja and one
CMake `Service` selection: OpenRC by default, or systemd with
`USE=systemd`. It deliberately carries no Manifest or checksum; verify the
published release archive and generate a local Manifest on a Gentoo host.
The Nix/NixOS templates under `contrib/nix/` use a local `src`/`version`
parameter, `WITH_LIBRARY=OFF`, no `/etc` or `/var` package ownership, and
a disabled-by-default `services.openi2pd` module that creates
`i2pd.service` with the `i2pd` account, `SIGINT`, `KillMode=mixed`,
`TimeoutStopSec=660` and `0700` directories. The GNU Guix templates under
`contrib/guix/` use `cmake-build-system`/Ninja with a local-file or
caller source (no invented base32 hash), and a service type extending
`shepherd-root-service-type` with the `i2pd` account, foreground service,
`0700` directories and `SIGINT`/660-second Shepherd stop (process-group
caveat). These templates still require builds and runtime tests. No Gentoo overlay,
Nix channel/cache or Guix channel/substitute is published, and no build,
account, service or upgrade result is claimed. See
[Gentoo Linux](../../../docs/packaging/GENTOO.md), [Nix and NixOS](../../../docs/packaging/NIX.md) and
[GNU Guix](../../../docs/packaging/GUIX.md).

## Windows packaging contract

The Windows contract is documented in [Windows packaging](../../../docs/packaging/WINDOWS.md) and
implemented by `build/win_installer.iss`, `build/build_mingw.cmd`,
`build/windows-runtime.sh` and `build/windows-manual/`. The maintained
target is Windows 10+ x86_64 (x86 remains source-only), the release ZIP
must carry the verified `openi2pd.chm` and staged runtime DLL licences
(`runtime-licenses/PACKAGES` and `SHA256SUMS`), and the release helper
does not package `i2pdctl` or a Perl runtime. Installer userappdata seeds
under `%APPDATA%\i2pd` are `onlyifdoesntexist uninsneveruninstall` so
operator configuration and sensitive runtime state survive upgrade and
uninstall. Historical 4.1.0 Windows release artifacts are recorded in
the readiness register; the current tree's installer build, clean
install, upgrade, uninstall, CHM walkthrough, `%APPDATA%` preservation
and service/AppContainer runtime validation have no dedicated opt-in
lane and remain **Pending CI**. No installer or runtime support beyond
that historical artifact is claimed.

## FreeBSD and macOS portability records

FreeBSD and macOS are **Blocked** and **not supported**: the CMake
platform gate rejects them before target configuration, the Homebrew
formula is Linux-only (`depends_on :linux`), no rc.d or launchd service
definition exists, and neither platform has a ported sandbox/privilege
separation backend or package recipe. Their design records in
[FreeBSD status](../../../docs/packaging/FREEBSD.md) and [macOS status](../../../docs/packaging/MACOS.md) list the
platform gates, path/account/service, sandbox and build/dependency
prerequisites that must be satisfied before a recipe or support claim.
No `contrib/freebsd/` skeleton, launchd plist, macOS bottle or package
exists.


See the [previous Fedora review](https://github.com/daviduhden/openi2pd/blob/2d41b35c2bec1c03a0dc0b78d74fe653c83c72d3/docs/packaging/FEDORA.md#validation-status)
for failed run 51415543068, dependency and SELinux changes, and the
scope of the later Mock rebuild.

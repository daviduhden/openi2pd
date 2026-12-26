<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/COMPATIBILITY.

Tracks per-distribution packaging, security, build, install, runtime
and update compatibility with explicit static/pending statuses.
-->

# Packaging compatibility matrix

For 4.2.0, distinguish the candidate source used by distribution CI
from the 4.1.0 archive still pinned by Homebrew and Pacman. RPM checks
the manifest filename before digest verification. No existing result
establishes upgrade safety for the [candidate](../releases/4.2.0.md).

This matrix records the status of the maintained distribution packaging.
A recipe existing in the tree does **not** make a distribution supported:
only a manual CI run on the exact published revision can change a cell to
`Build validated`, `Install validated`, `Service validated` or
`Full compatibility verified`. The default manual packaging lanes passed on
`79cf34a95` (2026-12-24) as recorded per row and below; those results are
historical evidence for that commit revision. Follow-up packaging
corrections in the current tree (Arch/Artix hicolor-icon-theme, non-debug
split and prefix-map changes with strict namcap/package-set/payload checks;
Debian metadata, NEWS and policy-rc.d fixture corrections; docs TSV install
filter and Homebrew documentation wording) remain **Implemented / static**,
**Pending CI compilation** and **Pending CI tests** until a fresh manual
dispatch passes. The new local Gentoo/Portage overlay template, Nix/NixOS
and GNU Guix package/service templates, the Windows ZIP/installer contract
and the blocked FreeBSD/macOS portability records are **Implemented / static**,
**Pending CI compilation** and **Pending CI tests**; they do not
change any platform to supported and no recipe is published to a
distribution repository, channel, cache or bottle store. Unselected
opt-in/VM, service-start, Windows installer/upgrade and enforcing-security
cells remain **Pending CI**, **Pending research** or **Blocked** as noted
below. A separate docs-only tracking commit may follow the validated code
revision; each cell names the evidence run.

## Status vocabulary

| Status | Meaning |
|---|---|
| `Pending research` | Distribution release behavior, dependency availability or policy has not been verified; no claim is made. |
| `Design complete` | Package layout, paths, service and security integration have been designed and documented, but no recipe/evidence exists yet for that exact item. |
| `Implemented` | Recipe, manifest, profile or documentation exists in this tree. |
| `Reviewed statically` | Source or documentation has been reviewed statically without compiling, packaging or running it. |
| `Pending CI` | The relevant manual workflow has not yet passed on the current revision for this item. |
| `Build validated` | A manual CI run built the package/artifact from the named revision and distribution. |
| `Install validated` | A manual CI run installed the package/artifact in the named environment. |
| `Service validated` | A manual CI run started, stopped and verified the service with the selected init/security configuration. |
| `Full compatibility verified` | Build, install, service and update behavior all passed in the named distribution environment and the evidence is recorded. |
| `Blocked` | A required environment or prerequisite is unavailable or known incompatible (for example, a default compiler below the C++23 floor or missing KVM), so the item cannot currently be validated. |

The published **openi2pd 4.1.0** release artifacts were validated by CI on
the tagged revision and are historical release evidence in the
[4.1.0 readiness register](../release/4.1.0-readiness.md). They are not
validation of the new distribution recipes below and do not create a new
version or release. The historical validated rows are recorded in the
release register; no row in this matrix is `Full compatibility verified`
for the new packaging.

## Required matrix

`Formato`, `Init` and `Seguridad` name the intended mechanism followed by
its status in parentheses; the validation columns use the vocabulary above.
Architectures listed are those claimed for the recipe; a distribution may
support more architectures without this matrix claiming them.

| Distribución | Versión | Arquitectura | Formato | Init | Seguridad | Build | Instalación | Ejecución | Actualización |
|---|---|---|---|---|---|---|---|---|---|
| Fedora | 44 | x86_64 | RPM (Implemented) | systemd (Implemented) | SELinux targeted (Compile validated; enforcing Pending CI) | Build validated | Pending CI | Pending CI | Pending CI |
| Fedora | 45 | x86_64 | RPM (Implemented) | systemd (Implemented) | SELinux targeted (Compile validated; enforcing Pending CI) | Build validated | Pending CI | Pending CI | Pending CI |
| Fedora | Rawhide | x86_64 | RPM (Implemented) | systemd (Implemented) | SELinux targeted (Compile validated; enforcing Pending CI) | Build validated | Pending CI | Pending CI | Pending CI |
| Fedora Atomic Silverblue/Kinoite/Sway/Budgie | current release | x86_64 | RPM layered/bootc (Implemented) | systemd (Implemented) | SELinux targeted (Reviewed statically) | Pending CI | Pending CI | Pending CI | Blocked (bootc VM needs KVM; layered rollback unvalidated) |
| Fedora CoreOS/Universal Blue/Secureblue-style images | current release | x86_64 | RPM/bootc image (Implemented) | systemd (Implemented) | SELinux targeted (Reviewed statically) | Pending CI | Pending CI | Pending CI | Blocked (bootc/rpm-ostree rollback unvalidated; KVM unavailable in hosted run) |
| Debian | 13 Trixie (stable) | amd64 | DEB (Implemented) | systemd + SysV fallback (Implemented) | AppArmor (Parse validated; enforcing Pending CI) | Build validated | Install validated | Pending CI | Install validated (upgrade lifecycle) |
| Debian | 12 Bookworm (oldstable) | amd64 | DEB (Implemented) | systemd + SysV fallback (Implemented) | AppArmor (Implemented) | Blocked (default GCC 12 and Boost 1.74/no JSON/URL below floors) | Pending research | Pending research | Pending research |
| Debian | testing/unstable | amd64 | DEB (Implemented) | systemd + SysV fallback (Implemented) | AppArmor (Parse validated; enforcing Pending CI) | Build validated | Install validated | Pending CI | Pending CI |
| Devuan | Excalibur 6 (stable) | amd64 | DEB (Implemented) | SysVinit default; OpenRC/runit optional (Implemented) | AppArmor optional (Parse validated; enforcing Pending CI) | Build validated | Install validated | Pending CI | Pending CI |
| Devuan | Daedalus 5 (oldstable/LTS) | amd64 | DEB (Implemented) | SysVinit default; OpenRC/runit optional (Implemented) | AppArmor optional (Implemented) | Blocked (g++-12 and Boost 1.74/no boost-json/url below floors) | Pending research (backports needed) | Pending research | Pending research |
| Devuan | Freia/Ceres | amd64 | DEB (Implemented) | SysVinit default; OpenRC/runit optional (Implemented) | AppArmor optional (Parse validated; enforcing Pending CI) | Build validated | Install validated | Pending CI | Pending CI |
| Ubuntu | 24.04 Noble LTS | amd64 | DEB (Implemented) | systemd + SysV fallback (Implemented) | AppArmor (Parse validated; enforcing Pending CI) | Build validated | Install validated | Pending CI | Pending CI (opt-in lifecycle skipped) |
| Ubuntu | 26.04 Resolute LTS | amd64 | DEB (Implemented) | systemd + SysV fallback (Implemented) | AppArmor (Parse validated; enforcing Pending CI) | Build validated | Install validated | Pending CI | Pending CI |
| Ubuntu | 26.10 Stonking | amd64 | DEB (Implemented) | systemd + SysV fallback (Implemented) | AppArmor (Parse validated; enforcing Pending CI) | Build validated | Install validated | Pending CI | Pending CI |
| Arch Linux | rolling | x86_64 | Pacman (Implemented) | systemd (Implemented) | Pending research (no maintained MAC policy package) | Build validated (79cf34a95; strict recipe pending) | Install validated (79cf34a95; strict recipe pending) | Pending CI | Install validated (pacman upgrade; 79cf34a95) |
| Artix Linux | rolling (OpenRC) | x86_64 | Pacman (Implemented) | OpenRC (Implemented) | Pending research | Build validated (79cf34a95; strict recipe pending) | Install validated (79cf34a95; strict recipe pending) | Pending CI | Install validated (pacman upgrade; 79cf34a95) |
| Artix Linux | rolling (runit) | x86_64 | Pacman (Implemented) | runit (Implemented) | Pending research | Build validated (79cf34a95; strict recipe pending) | Install validated (79cf34a95; strict recipe pending) | Pending CI | Install validated (pacman upgrade; 79cf34a95) |
| Artix Linux | rolling (s6) | x86_64 | Pacman (Implemented) | s6 (Implemented) | Pending research | Build validated (79cf34a95; strict recipe pending) | Install validated (79cf34a95; strict recipe pending) | Pending CI | Install validated (pacman upgrade; 79cf34a95) |
| Artix Linux | rolling (dinit) | x86_64 | Pacman (Implemented) | dinit (Implemented) | Pending research | Build validated (79cf34a95; strict recipe pending) | Install validated (79cf34a95; strict recipe pending) | Pending CI | Install validated (pacman upgrade; 79cf34a95) |
| Homebrew | Linux (Linuxbrew) | x86_64, arm64 | Homebrew formula (Implemented) | brew services user unit (Implemented) | Pending research (no packaged MAC policy) | Build validated (published v4.1.0 source via formula; 79cf34a95) | Install validated (published v4.1.0 source via formula; 79cf34a95) | Pending CI | Pending CI |
| Gentoo Linux | rolling | amd64 | Portage overlay ebuild (Implemented; statically reviewed) | OpenRC default; systemd via USE (Implemented; statically reviewed) | Pending research (no packaged MAC policy) | Pending CI | Pending CI | Pending CI | Pending CI |
| Nix / NixOS | nixpkgs/unstable | x86_64 (template) | Nix expression/NixOS module (Implemented; statically reviewed) | systemd i2pd.service via module (Implemented; statically reviewed) | Pending research (module hardening only) | Pending CI | Pending CI | Pending CI | Pending CI |
| GNU Guix | rolling | x86_64 (template) | Guix package/service template (Implemented; statically reviewed) | GNU Shepherd (Implemented; statically reviewed) | Pending research (process-group stop caveat) | Pending CI | Pending CI | Pending CI | Pending CI |
| Windows | 10/11 | x86_64 | ZIP + Inno Setup installer (Implemented; statically reviewed) | Manual/Windows service; installer does not register or start it (Pending research) | Named Pipe, tokens, Job Objects (Implemented; statically reviewed; runtime Pending CI) | Pending CI | Pending CI | Pending CI | Pending CI |
| Static musl / container | 4.1.0 source | x86_64 (static), amd64 container | static DEB/RPM + OCI image (Implemented) | systemd (Implemented) | Pending research (AppArmor/SELinux omitted in static packages) | Build validated | Pending CI | Pending CI | Pending CI |
| OpenBSD | 8.0 (port template) | amd64 | pkg/PLIST template (Implemented) | rc.d (Implemented) | pledge/unveil (Implemented) | Pending CI | Pending CI | Pending CI | Pending CI |
| FreeBSD | pending research | amd64 | None (Blocked: CMake rejects FreeBSD) | rc.d design pending (Blocked) | Pending research (no sandbox backend) | Blocked (CMake platform gate) | Pending research | Pending research | Pending research |
| macOS | pending research | arm64/x86_64 design | None (Blocked: CMake rejects Darwin; Homebrew formula Linux-only) | launchd design pending (Blocked) | Pending research (no sandbox backend) | Blocked (CMake platform gate) | Pending research | Pending research | Pending research |

## Distribution notes and evidence gaps

### Fedora and Atomic/bootc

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
Fedora 44/45/Rawhide RPM builds, all 211 `%check` tests, rpmlint, Mock and
SELinux policy compilation; the opt-in Cloud/Atomic VM jobs were skipped, so
VM installation, service execution and SELinux enforcing remain pending.
The published v4.1.0 source asset predates the SELinux packaging files; the
stable spec now fails clearly on that archive, and pre-release CI supplies a
deterministic current-commit archive instead of inventing a new digest. The
Fedora SELinux enforcing VM, service lifecycle and upgrade checks remain
**Pending CI**; bootc/rpm-ostree rollback is **Blocked** on the hosted runner
without KVM and its single-boot helper does not validate rpm-ostree
layering/rollback. See [Fedora RPM packages](FEDORA.md) and
[Fedora Atomic and bootc](FEDORA-ATOMIC.md). No Fedora repository or COPR
is published.

### Debian, Devuan and Ubuntu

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
candidate package revision is `4.2.0-1`. Devuan runit enablement uses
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
`newer-standards-version`) are classified in [Debian packages](DEBIAN.md)
without suppression. Both AppArmor profiles are
installed and conditionally loaded when the helper exists; enforcing
validation remains pending and static-package policy inclusion remains a
separate design decision. Ubuntu's archive may contain an upstream `i2pd`
package with the same name and paths; it is not an update path and conflicts
must be resolved before installing local packages. No Debian/Devuan/Ubuntu
repository or PPA is published. See [Debian packages](DEBIAN.md),
[Devuan packages](DEVUAN.md), [Ubuntu packages](UBUNTU.md) and
[AppArmor profiles](APPARMOR.md).

### Arch Linux and Artix Linux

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
the implicit debug split, map build paths and require fresh strict helper
validation. Official container images set pacman `NoExtract` rules for
`/usr/share/doc`, `/usr/share/man` and `/usr/share/info`, so validation
checks those package-owned paths through pacman file lists and checks other
payload on disk. No AUR, official Arch repository or Artix repository
publication exists. The opt-in clean-chroot/VM boot, actual service
start/stop and booted rollback checks remain **Pending CI**. See
[Arch Linux packages](ARCH.md), [Artix Linux packages](ARTIX.md) and
[Pacman package contract](PACMAN.md).

### Homebrew on Linux, static packages and containers

Homebrew is Linux-only; macOS remains unsupported until upstream CMake
supports it. Historical manual run `51415543679` reported seven formula
style offenses that were corrected. Manual run `51614061005` on `79cf34a95`
passed style, strict online audit, source build/install, formula test,
linkage, services info and layout checks on both x86_64 and arm64 by
building the formula's published v4.1.0 release source archive, not the
current-tree source revision. ARM64 verification exited with status 132
again in `51821724284` after `51612713299`. See the
[Homebrew evidence requirements](HOMEBREW.md). Current-tree source validation
and formula changes remain **Pending CI**. No bottles are published and the
service is not started. The workflow validates the tap copy with
`--tap-formula` and requires canonical `etc/i2pd`, `share/i2pd` and
`var/lib/i2pd` paths; noncanonical `openi2pd` path spellings are rejected. `brew services` is a
user unit without dedicated `i2pd` account, sysusers/tmpfiles or
SELinux/AppArmor policy, and its stop path does not guarantee the packaged
`SIGKILL`/drain semantics. No bottles are published.
See [Homebrew on Linux](HOMEBREW.md).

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
documented in [Reproducibility](REPRODUCIBILITY.md). See
[Installing openi2pd](../user-guide/install.md) for local commands.

### OpenBSD

The OpenBSD port template under `contrib/openbsd/port/` is maintained
statically. The PLIST now keeps `share/examples/var/i2pd/subscriptions.txt`
root-owned and read-only, while the `_i2pd`-owned state directory is mode
`0700` and supplies write/atomic-replace authority for live runtime data.
The upstream `net/i2pd` port is a different package; no openi2pd port or
package archive is published. `pkg_create`, `pkg_add`, rc.d and pledge/unveil
validation remain **Pending CI**. See
[OpenBSD validation](../security/openbsd-validation.md) and the
[OpenBSD port template](../../contrib/openbsd/port/).

### Gentoo Linux, Nix/NixOS and GNU Guix templates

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
caveat). All three are **Implemented / static**, **Pending CI
compilation** and **Pending CI tests**; no Gentoo repository/overlay,
Nix channel/cache or Guix channel/substitute is published, and no build,
account, service or upgrade result is claimed. See
[Gentoo Linux](GENTOO.md), [Nix and NixOS](NIX.md) and
[GNU Guix](GUIX.md).

### Windows packaging contract

The Windows contract is documented in [Windows packaging](WINDOWS.md) and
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

### FreeBSD and macOS portability records

FreeBSD and macOS are **Blocked** and **not supported**: the CMake
platform gate rejects them before target configuration, the Homebrew
formula is Linux-only (`depends_on :linux`), no rc.d or launchd service
definition exists, and neither platform has a ported sandbox/privilege
separation backend or package recipe. Their design records in
[FreeBSD status](FREEBSD.md) and [macOS status](MACOS.md) list the
platform gates, path/account/service, sandbox and build/dependency
prerequisites that must be satisfied before a recipe or support claim.
No `contrib/freebsd/` skeleton, launchd plist, macOS bottle or package
exists.

## Preserved identifiers and transition notes

- Package/binary/service names remain `i2pd`, `i2pd-tui` and
  `i2pd.service`; the `i2pd` account/group and paths `/etc/i2pd`,
  `/var/lib/i2pd`, `/run/i2pd`, `/var/log/i2pd` and `/usr/share/i2pd`
  stay unchanged across distributions. OpenBSD uses `/var/i2pd`, and
  Homebrew uses prefix `etc`/`var` paths.
- There is **no `/etc/openi2pd` migration**. A distribution package that
  uses an `openi2pd` package name still installs the preserved technical
  identifiers and must declare conflicts/provides against upstream `i2pd`.
- The package split transition is deliberate: Debian/Devuan/Ubuntu split
  `i2pd` and `i2pd-tui` with `Breaks`/`Replaces` for the old binary path;
  Fedora splits `i2pd-tui`, `i2pd-tools`, `i2pd-selinux` and `i2pd-doc`
  from `i2pd`; Arch/Artix split the TUI, tools and documentation as
  declared by their `PKGBUILD`; Homebrew installs all binaries in one
  formula. On Debian, splitting `i2pd-tools` remains an open decision
  (`PKG-027`).
- `/etc/i2pd/subscriptions.txt` is a packaged sample and conffile; the
  daemon's live subscription path is under the data directory
  (`DataDirPath` / `addressbook.subscriptions`). Do not describe the
  `/etc` sample as live daemon subscription configuration without pointing
  the configuration at it explicitly.
- Sensitive runtime state lives under the data directory, not in packaged
  files: keys, netDb, torrent state, the hashed `i2pcontrol.passwd`
  credential artifact and opt-in `sybil-analysis/` blocklist/reports
  (`blocklist-sybil.txt`, `results/sybil-<epoch>.txt.gz`). Back up the
  complete private data directory and never include secrets in logs,
  package payloads or issue reports. Windows uses `%APPDATA%\i2pd`; Nix
  and Guix package outputs own only their store paths and the module/service
  creates or preserves the system paths at runtime.
- `SELinux openi2pd_core_state_writes=false` previously conflicted with
  mandatory lock/TUI socket writes; the policy now grants the `i2pd.lock`
  and TUI-socket writes separately from the legacy state-write tunable.
  This static correction and the move of default port labels to the
  `i2pd-selinux` scriptlet (`semanage port`) still require a fresh policy
  compile and enforcing VM run in [SELinux policy](SELINUX.md) before any
  write-denial or AVC-free claim.

## Update policy

A packaging change must preserve existing configuration and state across
upgrade, except that `/var` package payload is prohibited on Fedora and
state directories remain unowned. `conffiles` (Debian/Devuan/Ubuntu),
`%config(noreplace)` (RPM) and `backup=()` plus `.pacnew`/`.pacsave`
(pacman) preserve operator edits; review package updates before replacing
defaults. The Gentoo template has no Manifest or service enablement hook;
Nix/Guix package outputs own no `/etc` or `/var`; Windows userappdata
entries are `uninsneveruninstall`; all preserve configuration and state
until an explicit operator purge/removal. Removing a package must not
delete router keys/state; only an explicit purge (Debian `postrm purge`)
or manual operator removal deletes data. No distribution repository
channel exists, so upgrades are explicit local operations using verified
packages.

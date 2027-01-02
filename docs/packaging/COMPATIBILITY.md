<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/COMPATIBILITY.

Tracks per-distribution packaging, security, build, install, runtime
and update compatibility with explicit static/pending statuses.
-->

# Packaging compatibility matrix

For service upgrades retain the private data root, its `i2pd.lock`
inode and real `tags` and `destinations` subdirectories. Check service
ownership, SELinux and AppArmor denials on both fresh and reused
roots. A redirected child now refuses initialization. See the
[process contract](../security/process-capabilities.md).

In the historical Debian and Devuan unstable jobs on `6a67a2fbd`
([run 52629030827](https://github.com/daviduhden/openi2pd/actions/runs/52629030827)),
APT failed before compilation because a Perl TLS dependency required an
unavailable ABI. The revised [dependency sequence](DEBIAN.md#dependency-resolution)
passed the 4.3.0 Debian-derivatives validation on `089cd1795`
([run 53075190207](https://github.com/daviduhden/openi2pd/actions/runs/53075190207)).
Earlier build and installation rows in the table apply only to the revisions
that produced them.

The [optional Unix clients](README.md#optional-unix-clients) have
opt-in recipes for the Debian family, RPM, Nix and Guix. The RPM,
Nix and Guix OpenPGP mail variants are implemented statically only:
Fedora 45 and Rawhide provide GPGME 2.3.1 while Fedora 44's patched
2.0.1-6.fc44 remains below the CMake floor, and Guix selects its
`gpgme-2` variable because `gpgme` still names 1.24.1. Client runtime
behavior, provider selection on hosts, package ownership and install or
removal remain pending. The default 4.3.1 and 4.3.0 packages and the
fixed-source recipes for Pacman, Gentoo, Linux Homebrew and OpenBSD do not
include this opt-in split; the earlier 4.2.0 packages did not provide it
either. The static
bundles and Windows installer remain outside its scope, and optional Windows
clients are source-reviewed only.
All build/install/reproducibility results in the table below from the
4.2.0 campaign on `083c2f235` (or earlier revisions) are historical. The
4.3.0 exact-SHA manual campaign on `089cd1795` passed packaging, Debian
derivatives, Arch/Artix, Fedora RPM, AppArmor/reproducibility and service
lanes; optional VM/clean-chroot/piuparts jobs were skipped, and booted-host
enforcement or upgrade checks remain manual. The post-publication metadata
workflow updated Arch/Artix, Homebrew and RPM source references to the
verified 4.3.0 archive. On post-release commit `4aed8768c`, packaging-metadata
`53098103552`, Homebrew `53098398827`, Arch/Artix `53098420079` and Fedora
RPM `53098443070` validation passed; the Homebrew tap was synchronized at
`961eda9e` and validated in `53114167482`. The published 4.3.1 release
passed the exact-SHA manual campaign on commit `ee73c813d` (Linux
`53285016033`, OpenSSL 3/4 `53280244530`/`53280275787`, OpenBSD
`53280301470`, Windows `53280331152`, Android `53280355531`, validation
`53280448898`, packaging `53281656244`, Debian derivatives `53281865452`,
Arch/Artix `53281992091`, Fedora `53281690959`, AppArmor/reproducibility
`53282228479` and Homebrew `53283040268`), and metadata update
`53299564819` updated the distribution pins without moving `v4.3.1`.
Post-publication validation on `942358557` passed packaging-metadata
`53302581219`, Homebrew `53302644514`, Arch/Artix `53321324171` (fresh pass
after transient port-bind failure in `53303844522`) and Fedora RPM
`53303921190`; tap commit `4337827` passed formula `53302665808`. The table
below retains the historical 4.3.0 rows where noted.

The manual Debian stable matrix includes the default packages, both
clients, both clients with OTR and a separate OpenPGP mail configuration.
The OpenPGP cases use a patched GPGME 1.x on Debian stable and GPGME
2.x on testing. Each needs a supported GnuPG engine. Keep the non-root
provider report with the package revision that produced it. A successful
plain mail build gives no evidence about key import. The checks cover the
requested package set, installed help and dependencies, reinstallation,
removal and purge. See [optional build profiles](DEBIAN.md#optional-build-profiles).
The new directory and log handling in SysV, OpenRC, runit, s6 and s6-rc
still needs startup, rotation, stop and upgrade checks on each manager.

For Windows, verify the compiled manual before counting MSYS2 coverage.
On [`b2aa4621b`](https://github.com/daviduhden/openi2pd/actions/runs/52615803850)
MSVC passed, but mandoc stopped CHM generation and MSYS2 was skipped.
The [next Windows run on `6a67a2fbd`](https://github.com/daviduhden/openi2pd/actions/runs/52628969197)
completed the manual, MSVC and MSYS2 jobs. A rebuild with a different
workflow commit needs [separate provenance](../maintainers/continuous-integration.md#dispatching-a-workflow).

Start with the [4.3.1 release evidence](../releases/4.3.1.md#release-evidence).
The tagged source and distribution jobs used the same commit. Check
the published archive digest when updating recipes. The daemon upgrade
check covers configuration and transport keys. See the package jobs
for their separate installation and upgrade scope.

Use the linked release jobs for the exact revision and test scope. Older
Arch and Artix runs on `79cf34a95` allowed namcap errors. The stricter
4.3.0 checks on `089cd1795` cover split package contents and embedded build
paths; the historical 4.2.0 checks on `083c2f235` did the same for that
revision.

Treat each package build, installation, service start, upgrade and
enforcement test as a separate result. A successful build alone cannot
confirm that a service starts under SELinux or AppArmor. The Gentoo,
NixOS and Guix templates still need platform testing. FreeBSD, NetBSD and
macOS have an opt-in source path for development only.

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

## Package and service coverage

Use the [installation index](../user-guide/install.md) for downloads. The
[recipe catalog](README.md) lists source and package names. Each row
describes the indicated package or template. An OpenBSD archive and
a ports build have different installation requirements, as do the
Windows ZIP and installer. Rows without a full set of verified outcomes
leave service operation or upgrades open on that platform.

| Distribution | Version | Architecture | Package | Init | Security | Build | Installation | Service | Upgrade |
|---|---|---|---|---|---|---|---|---|---|
| Fedora | 44 | x86_64 | RPM (Implemented) | systemd (Implemented) | SELinux targeted (Compile validated; enforcing Pending CI) | Build validated (4.3.0; 089cd1795, 4aed8768c) | Pending CI | Pending CI | Pending CI |
| Fedora | 45 | x86_64 | RPM (Implemented) | systemd (Implemented) | SELinux targeted (Compile validated; enforcing Pending CI) | Build validated (4.3.0; 089cd1795, 4aed8768c) | Pending CI | Pending CI | Pending CI |
| Fedora | Rawhide | x86_64 | RPM (Implemented) | systemd (Implemented) | SELinux targeted (Compile validated; enforcing Pending CI) | Build validated (4.3.0; 089cd1795, 4aed8768c) | Pending CI | Pending CI | Pending CI |
| Fedora Atomic Silverblue/Kinoite/Sway/Budgie | current release | x86_64 | RPM layered/bootc (Implemented) | systemd (Implemented) | SELinux targeted (Reviewed statically) | Pending CI | Pending CI | Pending CI | Blocked (layered rollback requires a multi-deployment test) |
| Fedora CoreOS/Universal Blue/Secureblue-style images | current release | x86_64 | RPM/bootc image (Implemented) | systemd (Implemented) | SELinux targeted (Reviewed statically) | Pending CI | Pending CI | Pending CI | Blocked (missing multi-deployment rollback coverage) |
| Debian | 13 Trixie (stable) | amd64 | DEB (Implemented) | systemd + SysV fallback (Implemented) | AppArmor (Parse validated; enforcing Pending CI) | Build validated | Install validated | Pending CI | Install validated (upgrade lifecycle) |
| Debian | 12 Bookworm (oldstable) | amd64 | DEB (Implemented) | systemd + SysV fallback (Implemented) | AppArmor (Implemented) | Blocked (default GCC 12 and Boost 1.74/no JSON/URL below floors) | Pending research | Pending research | Pending research |
| Debian | testing/unstable | amd64 | DEB (Implemented) | systemd + SysV fallback (Implemented) | AppArmor (Parse validated; enforcing Pending CI) | Build validated | Install validated | Pending CI | Pending CI |
| Devuan | Excalibur 6 (stable) | amd64 | DEB (Implemented) | SysVinit default; OpenRC/runit optional (Implemented) | AppArmor optional (Parse validated; enforcing Pending CI) | Build validated | Install validated | Pending CI | Pending CI |
| Devuan | Daedalus 5 (oldstable/LTS) | amd64 | DEB (Implemented) | SysVinit default; OpenRC/runit optional (Implemented) | AppArmor optional (Implemented) | Blocked (g++-12 and Boost 1.74/no boost-json/url below floors) | Pending research (backports needed) | Pending research | Pending research |
| Devuan | Freia/Ceres | amd64 | DEB (Implemented) | SysVinit default; OpenRC/runit optional (Implemented) | AppArmor optional (Parse validated; enforcing Pending CI) | Build validated | Install validated | Pending CI | Pending CI |
| Ubuntu | 24.04 Noble LTS | amd64 | DEB (Implemented) | systemd + SysV fallback (Implemented) | AppArmor (Parse validated; enforcing Pending CI) | Build validated | Install validated | Pending CI | Pending CI (opt-in lifecycle skipped) |
| Ubuntu | 26.04 Resolute LTS | amd64 | DEB (Implemented) | systemd + SysV fallback (Implemented) | AppArmor (Parse validated; enforcing Pending CI) | Build validated | Install validated | Pending CI | Pending CI |
| Ubuntu | 26.10 Stonking | amd64 | DEB (Implemented) | systemd + SysV fallback (Implemented) | AppArmor (Parse validated; enforcing Pending CI) | Build validated | Install validated | Pending CI | Pending CI |
| Arch Linux | rolling | x86_64 | Pacman (Implemented) | systemd (Implemented) | Pending research (no maintained MAC policy package) | Build validated (4.3.0; strict container checks) | Install validated (4.3.0; strict container checks) | Pending CI | Install validated (4.3.0 pacman revision upgrade) |
| Artix Linux | rolling (OpenRC) | x86_64 | Pacman (Implemented) | OpenRC (Implemented) | Pending research | Build validated (4.3.0; strict container checks) | Install validated (4.3.0; strict container checks) | Pending CI | Install validated (4.3.0 pacman revision upgrade) |
| Artix Linux | rolling (runit) | x86_64 | Pacman (Implemented) | runit (Implemented) | Pending research | Build validated (4.3.0; strict container checks) | Install validated (4.3.0; strict container checks) | Pending CI | Install validated (4.3.0 pacman revision upgrade) |
| Artix Linux | rolling (s6) | x86_64 | Pacman (Implemented) | s6 (Implemented) | Pending research | Build validated (4.3.0; strict container checks) | Install validated (4.3.0; strict container checks) | Pending CI | Install validated (4.3.0 pacman revision upgrade) |
| Artix Linux | rolling (dinit) | x86_64 | Pacman (Implemented) | dinit (Implemented) | Pending research | Build validated (4.3.0; strict container checks) | Install validated (4.3.0; strict container checks) | Pending CI | Install validated (4.3.0 pacman revision upgrade) |
| Homebrew | Linux (Linuxbrew) | x86_64, arm64 | Homebrew formula (Implemented) | brew services user unit (Implemented) | Pending research (no packaged MAC policy) | Build validated (4.3.0 source via formula; 4aed8768c) | Install validated (4.3.0 source via formula; 4aed8768c) | Pending CI | Pending CI |
| Gentoo Linux | rolling | amd64 | Portage overlay ebuild (Implemented; statically reviewed) | OpenRC default; systemd via USE (Implemented; statically reviewed) | Pending research (no packaged MAC policy) | Pending CI | Pending CI | Pending CI | Pending CI |
| Nix / NixOS | nixpkgs/unstable | x86_64 (template) | Nix expression/NixOS module (Implemented; statically reviewed) | systemd i2pd.service via module (Implemented; statically reviewed) | Implemented / static (hardening and restart contract; source review only) | Pending CI | Pending CI | Pending CI | Pending CI |
| GNU Guix | rolling | x86_64 (template) | Guix package/service template (Implemented; statically reviewed) | GNU Shepherd (Implemented; statically reviewed) | Pending research (process-group stop caveat) | Pending CI | Pending CI | Pending CI | Pending CI |
| Windows | 10/11 | x86_64 | ZIP + Inno Setup installer (Implemented; statically reviewed) | Manual/Windows service; installer does not register or start it (Pending research) | Named Pipe, tokens, Job Objects (Implemented; statically reviewed; runtime Pending CI) | Pending CI | Pending CI | Pending CI | Pending CI |
| Static musl / container | 4.3.0 source | x86_64 (static), amd64 container | static DEB/RPM + OCI image (Implemented) | systemd (Implemented) | Pending research (AppArmor/SELinux omitted in static packages) | Build validated | Pending CI | Pending CI | Pending CI |
| OpenBSD | 8.0 (port template) | amd64 | pkg/PLIST template (Implemented) | rc.d (Implemented) | pledge/unveil (Implemented) | Pending CI | Pending CI | Pending CI | Pending CI |
| FreeBSD | experimental | amd64, arm64 pending | No release package | rc.d template only | Capsicum storage workers, source only | Pending native build | Pending | Pending | Blocked |
| NetBSD | experimental | amd64, arm64 pending | No release package | rc.d template only | Isolated workers unavailable | Pending native build | Pending | Pending | Blocked |
| macOS | experimental | arm64, x86_64 pending | Linux-only formula | Disabled launchd template | Isolated workers unavailable | Pending native build | Pending | Pending | Blocked |

## Reading the results

- [Fedora](FEDORA.md) builds include a separate SELinux policy. The
  [Atomic deployment guide](FEDORA-ATOMIC.md) covers layering and rollback.
  Verify the policy in enforcing mode after booting the target image.
- [Debian](DEBIAN.md), [Devuan](DEVUAN.md) and [Ubuntu](UBUNTU.md)
  share packaging sources. Match the release suffix on each DEB and
  check the [AppArmor profile](APPARMOR.md) with the selected service.
- On [Arch](ARCH.md) and [Artix](ARTIX.md), check the [package split](PACMAN.md)
  before replacing an upstream package. Use only one Artix init variant.
- [Linux Homebrew](HOMEBREW.md) uses a user service. The [4.3.0 archive
  build](https://github.com/daviduhden/openi2pd/actions/runs/53098398827)
  covered both Linux architectures without starting the service.
- [Windows](WINDOWS.md) and [OpenBSD](../security/openbsd-validation.md)
  have release archives. Confirm the selected installation method and
  account permissions separately. For local recipes, see [Gentoo](GENTOO.md),
  [NixOS](NIX.md) and [Guix](GUIX.md). [FreeBSD](FREEBSD.md), [NetBSD](NETBSD.md) and
  [macOS](MACOS.md) require the [development switch](../development/README.md#experimental-unix-ports).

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
  formula. Debian includes the tools in the router package.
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

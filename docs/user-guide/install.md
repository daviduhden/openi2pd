<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: install.

Documents project documentation.

-->

Installing openi2pd
===================

openi2pd is built and packaged from this repository. The router executable,
configuration file and data paths retain the `i2pd` name for compatibility;
distribution packages named `i2pd` may still point at the upstream PurpleI2P
project and are not automatically an update path for this fork.

The maintained distribution packaging is indexed in the
[packaging overview](../packaging/README.md) and tracked per environment in
the [compatibility matrix](../packaging/COMPATIBILITY.md):

- [Debian packages](../packaging/DEBIAN.md),
  [Devuan packages](../packaging/DEVUAN.md) and
  [Ubuntu packages](../packaging/UBUNTU.md) share the `debian/` source
  package (`i2pd` and separate `i2pd-tui`);
- [AppArmor profiles](../packaging/APPARMOR.md) for the router and TUI;
- [Arch Linux packages](../packaging/ARCH.md),
  [Artix Linux packages](../packaging/ARTIX.md) and the
  [Pacman package contract](../packaging/PACMAN.md);
- [Fedora RPM packages](../packaging/FEDORA.md),
  [Fedora Atomic and bootc](../packaging/FEDORA-ATOMIC.md) and the
  [SELinux policy](../packaging/SELINUX.md);
- [Homebrew on Linux](../packaging/HOMEBREW.md);
- [Gentoo Linux overlay template](../packaging/GENTOO.md),
  [Nix and NixOS templates](../packaging/NIX.md) and
  [GNU Guix templates](../packaging/GUIX.md);
- the [Windows packaging contract](../packaging/WINDOWS.md), plus the blocked
  [FreeBSD](../packaging/FREEBSD.md) and [macOS](../packaging/MACOS.md)
  portability records;
- [Reproducibility and reproducible builds](../packaging/REPRODUCIBILITY.md)
  and [init systems](../packaging/INIT-SYSTEMS.md).

These packaging additions are **Implemented / static**, **Pending CI
compilation** and **Pending CI tests**. Historical manual runs exposed
failures in Fedora/SELinux, Homebrew style and service-contract checkers;
corrections await fresh CI. No Debian/Devuan/Ubuntu/Arch/Artix/Fedora/COPR
package repository, PPA, AUR package, published RPM/DEB/Pacman assets or
Homebrew bottles exist yet. The published 4.1.0 release artifacts and
evidence remain those in the
[4.1.0 readiness register](../release/4.1.0-readiness.md), and the product
version under review is 4.2.0; these packaging additions do not create a new release.
All packaging keeps the established `i2pd` binary, service, user/group and
path identifiers (`/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd`,
`/var/log/i2pd`, `/usr/share/i2pd`); alternative `/etc/openi2pd`-style paths
are intentionally not introduced because persisted path renames require a
separate migration. The `/etc/i2pd/subscriptions.txt` file is a packaged
sample; the daemon's live subscription path comes from the data directory
configuration (`addressbook.subscriptions`).

## Installing the stable release (4.1.0)

The current stable release is openi2pd 4.1.0, a hardening and stability
release on the 4.0.0 baseline. Read the
[4.1.0 readiness register](../release/4.1.0-readiness.md),
[release notes](../../RELEASE.md) and [changelog](../../CHANGELOG.md) first.
The historical [4.0.0 readiness register](../release/4.0.0-readiness.md)
records the previous stable release. Select the correct platform and
architecture from the
[release assets](https://github.com/daviduhden/openi2pd/releases/tag/v4.1.0),
verify the published signature against the expected identity when a signature
is provided and run `sha256sum -c SHA256SUMS` and
`sha512sum -c SHA512SUMS` in the extracted bundle directory. Compare each
bundle's BUILDINFO with the tagged commit.
Never install an unsigned Android build over an existing app or replace the
production signing certificate.

Upgrading from 4.0.0 preserves the existing configuration, router and
destination keys, netDb data, tunnel definitions and I2PSnark
metadata/settings/resume data; no format migration is required. The
zero-length `i2pd.lock` file remains in use. Android 4.1.0 keeps
applicationId `dev.uhden.i2pd` and the production signing certificate; the
arm64-v8a production APK uses versionName `4.1.0` and versionCode `4010003`
(up from `4000003` in 4.0.0), with Java/AIDL/JNI namespace
`dev.uhden.i2pd.router`. Existing app data and Intent vocabulary remain
compatible; Android upgrades still require the same signing identity and an
increasing version code.

### Upgrade and recovery

Keep the zero-length `i2pd.lock` file in the data directory. The daemon
holds it from initialization through final persistence. Never delete or
replace it while a process may be active. A custom AppArmor profile must
permit locking it. Stop older binaries first because they do not share
this lock. Use a private local filesystem with reliable locking.

If startup rejects missing or inconsistent keys, stop all writers and
restore a consistent private backup. Do not remove individual key files
to force regeneration. Legacy DSA or ElGamal migration can change the
router identity. Verify provider support before upgrading.

1. Record the current version and package source. Stop transfers, stop
   the service cleanly and wait for its workers to finish. Keep only one
   writer for each data directory.
2. Back up the entire configuration, data directory and payloads privately.
   Preserve ownership and permissions. Include router and destination keys,
   torrent metadata, settings, resume data and address book files.
   Include the hashed I2PControl credential artifact `i2pcontrol.passwd`
   and opt-in `sybil-analysis/` files (`blocklist-sybil.txt` and
   `results/sybil-<epoch>.txt.gz`) when present; treat them as private
   secrets and never place them in logs, issues or package artifacts. On
   Windows the user data directory is `%APPDATA%\i2pd`.
   Record Android provider access separately. Copying a URI grants no access.
3. Upgrade the matching daemon, libraries, tools and TUI together.
   On Debian/Devuan/Ubuntu retain local conffiles and install the matching
   `i2pd-tui` package. On Arch/Artix use the matching `openi2pd` split
   packages, merge `.pacnew` files and keep `.pacsave` backups. On Fedora
   preserve `%config(noreplace)` files under `/etc/i2pd` and upgrade the
   matching `i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd-selinux` and
   `i2pd-doc` subpackages together. On Windows check runtime DLLs, the
   compiled `openi2pd.chm`, preserved `%APPDATA%\i2pd` configuration and
   note that the release helper does not package `i2pdctl` or require
   Perl. Android upgrades require the same package
   `dev.uhden.i2pd`, the same production signing identity and an increasing
   version code; 4.1.0 arm64 uses versionCode `4010003` over 4.0.0's
   `4000003`.
4. Verify `i2pd --version`, service startup, the existing router identity,
   configured clients, tunnel health and storage access. Recheck incomplete
   payloads before resuming uploads. Never disclose key material in reports.
5. On failure, stop the new service before restoring the complete private
   snapshot and matching previous binaries. Keep modified payloads separate
   until their integrity is checked. Avoid purge or app data deletion.

## Supported platforms

| Platform | Supported installation path |
|---|---|
| Linux | Build from source; native service definitions; maintained Debian/Devuan/Ubuntu (`debian/`), Arch/Artix (`contrib/arch/`, `contrib/artix/`), Fedora RPM (`contrib/rpm/`), Fedora Atomic/bootc and Linux Homebrew/Linuxbrew packages; static local Gentoo/Nix/NixOS/GNU Guix templates (`contrib/gentoo/`, `contrib/nix/`, `contrib/guix/`); AppArmor and SELinux policy |
| OpenBSD | Build from source or use the local `contrib/openbsd/` service recipe |
| Windows | Build with CMake/MSVC or MSYS2/Clang64, or use a fork release artifact; see the [Windows packaging contract](../packaging/WINDOWS.md) |
| Android | Build the integrated app under `android/` with OpenJDK 25 |
| Docker | Build the local image from `contrib/docker/Dockerfile` |

All newly added distribution recipes are **Implemented / static** and
await manual CI compilation, install, service and VM validation; only the
published 4.1.0 release artifacts are historically validated. See the
[compatibility matrix](../packaging/COMPATIBILITY.md) for per-platform
status and open gaps.

macOS, FreeBSD and Solaris are **not supported** by the CMake entry point,
which rejects them before configuring targets. Use upstream i2pd for those
platforms; do not treat upstream packages as openi2pd binaries. In particular,
the Linux-only `daviduhden/homebrew-openi2pd` tap is not supported on macOS;
the Homebrew core `i2pd` formula on macOS is upstream PurpleI2P i2pd. The
blocked portability, service and sandbox prerequisites are recorded in
[FreeBSD status](../packaging/FREEBSD.md) and
[macOS status](../packaging/MACOS.md); no recipe or support claim exists.

## Building from source

Read [build requirements](../devs/building/requirements.md) and then use the
guide for the target:

- [Linux and OpenBSD](../devs/building/unix.md)
- [Windows](../devs/building/windows.md)
- [Android](../devs/building/android.md)
- [Cross compilation](../devs/building/cross.md) (experimental, not a validated
  platform)

The build is CMake/Ninja and requires C++23. The POSIX make front-end delegates
to CMake and does not require GNU make. The daemon, TUI, tools, documentation
and `Service` installation components are selected independently; see
[CMake and POSIX Make](../build-system.md) and
[Service management](../service-management.md#cmake-install-selection).

```sh
cmake -S build -B build-output -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_SYSCONFDIR=/etc
cmake --build build-output --parallel
sudo cmake --install build-output --prefix /usr
```

Release artifacts are published on the
[openi2pd releases page](https://github.com/daviduhden/openi2pd/releases).
Linux and OpenBSD archives require their documented system libraries unless
using the static Linux build; verify checksums and BUILDINFO before upgrading.

## Windows

Build with the [Windows guide](../devs/building/windows.md), or use the
Windows x86_64 release `.zip` archive (which includes runtime DLLs and
`openi2pd.chm`). The x86 source-build path remains documented, but x86 is not a
maintained release artifact unless a CI lane builds and verifies it. The
Windows XP build path was removed because the C++23 toolchain and current
dependencies do not support it.

The optional TUI is built as `i2pd-tui.exe` next to `i2pd.exe` and uses a local
named pipe; it does not need ncurses or a network port. See
[TUI on Windows](../TUI-WINDOWS.md) for terminal, service-account and DACL
requirements and the [Windows packaging contract](../packaging/WINDOWS.md)
for the required compiled `openi2pd.chm`, runtime DLL/licence staging,
`%APPDATA%\i2pd` preservation, upgrade/uninstall checklist and the fact
that the release helper does not package `i2pdctl` or a Perl runtime. The
manual Windows CI lane exercises the build, tests and compiled manual; full
offline installer/upgrade validation remains pending and has no dedicated
opt-in lane yet.

## Android

Build the integrated Android app from `android/` with OpenJDK 25, Android SDK
platform 37, Build Tools 37.0.0 and NDK r30 LTS+. See
[Android app](../devs/building/android.md) and
[Android modernization](../android-modernization.md). The upstream F-Droid
package has a different application ID and is not an update path for this fork.

## Linux

Build from source using the [Unix guide](../devs/building/unix.md), or use the
maintained Debian/Devuan/Ubuntu, Arch/Artix, Fedora RPM, Fedora Atomic/bootc or
Linux Homebrew packaging recipes, or the static local Gentoo/Nix/NixOS/GNU
Guix templates. All packaging additions are **Implemented / static** and await
manual CI compilation and tests; the published 4.1.0 artifacts remain the
historical release set. See the
[packaging overview](../packaging/README.md) and
[compatibility matrix](../packaging/COMPATIBILITY.md) for status. Native
service definitions are available for systemd, GNU Shepherd, OpenRC, runit,
s6/s6-rc, SysVinit and dinit (minimum dinit 0.19), selected at install time
with the CMake `Service` component for the selected manager; the Artix
`openi2pd-dinit` package also supplies the `/etc/dinit.d/i2pd` descriptor.
See [Service management](../service-management.md) and
[Init systems](../packaging/INIT-SYSTEMS.md) for enabling, start/stop, status,
reload, logging and hardening notes. The TUI is an interactive client, not a
service.

### Debian, Devuan and Ubuntu

The maintained `debian/` package set is shared by Debian, Devuan and Ubuntu
and provides `i2pd` (router, configuration, service definitions, man pages and
native tools) and `i2pd-tui` (interactive ncurses client plus its desktop
launcher/icons). No repository, PPA or archive is published; build local
packages with debhelper, CMake and Ninja and install the resulting files:

```sh
dpkg-buildpackage -us -uc -b
sudo apt install ./i2pd_4.2.0-1_amd64.deb ./i2pd-tui_4.2.0-1_amd64.deb
dpkg -L i2pd
dpkg -L i2pd-tui
systemctl status i2pd
service i2pd status
```

The TUI socket is mode 0600 and peer-checked against the daemon account, so run
`i2pd-tui --service` as the `i2pd` service account (for example with
`sudo -u i2pd i2pd-tui --service`) or configure a socket with matching
ownership. The package installs both a systemd unit and a SysV init script. On
a systemd host the `service` command reaches the same unit; on a SysV-only host
(Devuan) it runs the init script. Do not enable both independently. On Devuan
enable through SysVinit (`sudo update-rc.d i2pd defaults`, `sudo service i2pd
start`); OpenRC/runit definitions are optional manual installations. See
[Debian packages](../packaging/DEBIAN.md), [Devuan
packages](../packaging/DEVUAN.md) and [Ubuntu
packages](../packaging/UBUNTU.md). Configuration files such as
`/etc/i2pd/i2pd.conf`, `/etc/i2pd/tunnels.conf` and `/etc/default/i2pd` are
conffiles, so local edits survive upgrades. `apt remove` keeps data and
conffiles; `apt purge` removes package-owned configuration files, the
package-owned empty directories, keys and logs while preserving
administrator-added files under `/etc/i2pd`. A pre-existing real
`/var/lib/i2pd/certificates` directory is moved to a collision-safe
`certificates.dpkg-old*` name before the packaged compatibility symlink is
installed. The Debian package revision is `4.2.0-1`; local builds honor
`DEB_BUILD_OPTIONS=parallel=N`, `noopt` and `nodoc`, and `debian/watch`
relies on `Files-Excluded: debian` without a `+ds` suffix. The packaged
`/etc/i2pd/subscriptions.txt` is a sample, not the daemon's live subscription
path unless configured explicitly. See [Debian and Ubuntu service
management](../service-management.md#debian-and-ubuntu) for package, conffile,
purge, TUI-socket and coexistence details.

Distribution packages named `i2pd` in Debian/Ubuntu/Arch/Artix/Gentoo/Void
and other archives generally track upstream PurpleI2P, not this fork. They
may lack the C++23 changes, local TUI, native torrent console and
fork-specific security work, and must not be installed over openi2pd packages
that own the same paths. The old third-party Debian repository, Ubuntu PPA,
Fedora COPR and Flathub application are not maintained as openi2pd release
channels; the maintained `debian/` and `contrib/rpm/` recipes are separate
from those unmaintained channels.

### AppArmor on Debian, Devuan and Ubuntu

The Debian packages install the router profile with `i2pd` and the
[`contrib/apparmor/usr.bin.i2pd-tui`](../../contrib/apparmor/usr.bin.i2pd-tui)
profile with `i2pd-tui` through `dh_apparmor` (`apparmor` is
optional/Suggests); enforcing validation remains pending manual CI. The
router profile allows anchored worker re-exec (`mixr`) in the same profile
without separate per-worker AppArmor hats; see
[AppArmor profiles](../packaging/APPARMOR.md) for paths, local includes,
enforcing verification and why complain/unconfined workarounds are not
allowed. Add site-specific paths to
`/etc/apparmor.d/local/usr.bin.i2pd`. No enforcing-kernel test exists yet.

### Arch Linux and Artix Linux

Arch and Artix recipes live under `contrib/arch/` and `contrib/artix/` and
use `PKGBUILD`/`.SRCINFO` with `openi2pd` package names that provide/conflict
with upstream `i2pd`. Build and install local packages only (no AUR or
distribution repository publication exists):

```sh
cd contrib/arch/openi2pd
makepkg --syncdeps --cleanbuild
sudo pacman -U ./openi2pd-4.1.0-1-x86_64.pkg.tar.zst
```

Regenerate `.SRCINFO` with `makepkg --printsrcinfo > .SRCINFO` after editing
`PKGBUILD`. On Arch, systemd/sysusers/tmpfiles integration creates the account
and private directories; enable explicitly with `sudo systemctl enable --now
i2pd`. On Artix install the matching `openi2pd-openrc`, `openi2pd-runit`,
`openi2pd-s6` or `openi2pd-dinit` variant instead of assuming systemd, create
the account/directories if the variant/install script does not, and use the
selected init's commands (`rc-update add i2pd default` / `rc-service i2pd
start`, `sv up i2pd`, s6/s6-rc actions, or `dinitctl enable i2pd` / `dinitctl
start i2pd`). Verify exact package names in the checked-in `PKGBUILD`. Merge
`.pacnew` files after upgrades and keep `.pacsave` backups; `/etc/i2pd` is
listed in `backup=()`. See [Arch Linux packages](../packaging/ARCH.md),
[Artix Linux packages](../packaging/ARTIX.md) and [Pacman package
contract](../packaging/PACMAN.md). No clean-chroot, pacman install or init
service run exists yet.

### Fedora RPM

The maintained [`contrib/rpm/`](../../contrib/rpm) recipes target Fedora 44,
Fedora 45 and Rawhide and provide the `i2pd`, `i2pd-tui`, `i2pd-tools`,
`i2pd-selinux` and `i2pd-doc` subpackages. They build with CMake/Ninja, keep
configuration under `/etc/i2pd` with `%config(noreplace)`, use declarative
`sysusers.d`/`tmpfiles.d` account and directory creation
(`/usr/lib/sysusers.d/i2pd.conf` and `/usr/lib/tmpfiles.d/i2pd.conf`), avoid
package-owned `/var` payload or service start on install, and run
unit-labeled tests in `%check` with a temporary OpenSSL configuration
allowing SHA-1 signatures for the legacy DSA-SHA1 fixtures. No Fedora
package repository or published RPM
assets are currently available; build local RPMs with `rpmbuild` or Mock as
described in [Fedora RPM packages](../packaging/FEDORA.md). Historical manual
run `51415543068` failed on the RPM `pkgconfig(systemd)` dependency, SELinux
`portcon` compile and missing KVM in VM lanes; static corrections await fresh
CI, so treat build/install/service/SELinux behavior as **Pending CI**.
Installation does not enable the `i2pd.service` unit; enable it explicitly
after verifying configuration and SELinux status.

### Fedora Atomic and bootc

The same package split is designed for Fedora Atomic variants (Silverblue,
Kinoite, Sway Atomic, Budgie Atomic, CoreOS, Universal Blue and Secureblue)
and bootc images. No runtime writes under `/usr` (and no hand-authored
`/usr/etc` defaults) are permitted: install RPMs with `rpm-ostree` or bake
them into a bootc Containerfile, then reboot into the new deployment.
`/etc/i2pd` follows the ostree/bootc three-way merge and may be transient in
`etc.transient` deployments; `/var/lib/i2pd` state persists across
deployments. Rollback and multi-deployment behavior remain unvalidated by
the current single-boot helper; the hosted VM lane also lacked KVM in the
historical run. See [Fedora Atomic and bootc](../packaging/FEDORA-ATOMIC.md)
for `rpm-ostree` and `bootc` commands, SELinux relabeling and rollback
limits. Real VM validation is still **Pending CI**.

### SELinux policy

On Fedora enforcing-mode hosts, the `i2pd-selinux` subpackage installs the
`openi2pd` policy module for the router core, privilege-separation worker
domains and `i2pd-tui`. It defines port labels and booleans for the default
service ports, optional syslog, UPnP and core state writes. See
[SELinux policy](../packaging/SELINUX.md) for types, paths, booleans and
enforcing-mode troubleshooting. Do not disable enforcement, use `chcon`, make
domains permissive/unconfined or add `dontaudit` rules to silence denials.

### Linux Homebrew (Linuxbrew)

The Linux-only Homebrew tap is
<https://github.com/daviduhden/homebrew-openi2pd>. On a Linux Homebrew
installation, install as your normal user (never with `sudo`):

```sh
brew tap daviduhden/homebrew-openi2pd
brew install daviduhden/openi2pd/openi2pd
```

The formula builds from the v4.1.0 release source asset with CMake/Ninja and
Homebrew dependencies, keeps configuration under the prefix `etc/i2pd` and
state/logs under prefix `var`, and manages the router as a logged-in user
service through `brew services`. macOS Apple Silicon/Intel is not supported by
openi2pd and no macOS bottles are built; use the upstream core `i2pd` formula
on macOS instead. No openi2pd Homebrew bottles are published or validated yet;
historical manual run `51415543679` reported seven formula style offenses
that were fixed statically and await fresh CI. The formula conflicts with the
core `i2pd` formula. See [Homebrew on Linux](../packaging/HOMEBREW.md) for
paths, services semantics, bottle status and troubleshooting.

### Gentoo, Nix/NixOS and GNU Guix templates

Local templates live under `contrib/gentoo/`, `contrib/nix/` and
`contrib/guix/`. They are **Implemented / static**, **Pending CI compilation**
and **Pending CI tests**, are not published to a distribution repository,
channel or cache, and have no local build, install or service result for this
revision. The Gentoo ebuild uses EAPI 8, CMake/Ninja, `KEYWORDS=""`, a
`!net-vpn/i2pd` blocker and one service selection (OpenRC default, systemd
via USE) with no checked-in Manifest or checksum; verify the release archive
and generate a local Manifest on a Gentoo host. The Nix template takes
`src`/`version` parameters, sets `WITH_LIBRARY=OFF`, owns no `/etc` or `/var`
paths and provides a disabled-by-default `services.openi2pd` module for
`i2pd.service` with `KillSignal=SIGINT`, `KillMode=mixed` and
`TimeoutStopSec=660`. The Guix template uses `cmake-build-system`/Ninja and
a `shepherd-root-service-type` service with `SIGINT`/660-second grace and a
process-group stop caveat. All preserve the `i2pd` account, service and
paths and must not be installed or enabled alongside upstream `i2pd`; read
[Gentoo Linux](../packaging/GENTOO.md), [Nix and NixOS](../packaging/NIX.md)
and [GNU Guix](../packaging/GUIX.md) before using them.

## OpenBSD

Build from source with the [Unix guide](../devs/building/unix.md), or use the
local service files and sandbox notes in `contrib/openbsd/`. The upstream
`net/i2pd` port is separate from this fork, and the openi2pd port template
under `contrib/openbsd/port/` is not published or validated. The PLIST
packages `share/examples/var/i2pd/subscriptions.txt` as a root-owned
read-only sample; the `_i2pd`-owned `/var/i2pd` directory is mode `0700` and
supplies write/atomic-replace authority for live runtime files. See the
[OpenBSD validation checklist](../security/openbsd-validation.md) for the
pledge/unveil, TUI socket, pidfile and SIGHUP/SIGUSR1 evidence that must be
collected on a real OpenBSD host.

## Docker

Build a local image from `contrib/docker/Dockerfile`; no prebuilt upstream
image is required. The runtime image creates a dedicated `i2pd` group and
unprivileged `i2pd` account, owns a private `0700 /home/i2pd/data` volume and
keeps the baked image configuration root-owned and read-only. The entrypoint
sets `umask 077`, changes to `DATA_DIR`, links the read-only certificate tree
into the persisted volume, prepends `DEFAULT_ARGS` and `exec`s the router as
PID 1; keys, netDb and torrent state persist only while the volume is kept.
The container configuration disables the TUI socket because there is no
terminal, and `docker stop` sends `SIGTERM` (the prompt stop) with Docker's
default timeout; request the 600-second transit drain with `docker kill
--signal=INT` and a stop timeout of at least 660 seconds. The HTTP
administrative console has been removed; use the native `i2pd-tui` client
over its local IPC channel for status and administration. Container build and
runtime behavior are **Pending CI**; no runtime validation is claimed.

## Verifying an installation

The binary is still named `i2pd`:

```sh
i2pd --version
i2pd --help
```

For a user process, data is stored in `~/.i2pd` on Linux and OpenBSD. With
`--service`, OpenBSD uses `/var/i2pd`, while Linux uses `/var/lib/i2pd`.
`--datadir` overrides these defaults. Windows uses the application data folder;
the Android app uses an app-specific `open-i2pd` directory. The local TUI is
optional and connects to the router over a mode-0600 local socket; it is not a
daemon dependency.

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# Installing OpenI2Pd

The router executable, configuration files and data paths retain the `i2pd`
name for compatibility. Distribution packages named `i2pd` may point at the
upstream PurpleI2P project and are not automatically an update path for this
fork. Check the package origin before installing it over an existing tree.

Choose an installation method from the [platform table](#supported-platforms).
The project distributes release packages through GitHub Releases. A recipe in
this repository does not establish availability in a distribution archive,
COPR, PPA, AUR or other repository.

The packaged Linux services use the traditional `i2pd` account and paths
`/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd`, `/var/log/i2pd` and
`/usr/share/i2pd`. The packaged `/etc/i2pd/subscriptions.txt` is a sample.
Check the live subscription file under the data directory and the
`addressbook.subscriptions` setting before changing sources.

## Release status

The latest published stable release is **4.3.0**. Read the
[4.3.0 release notes](../releases/4.3.0.md) and the
[4.2.0 upgrade record](../releases/4.2.0.md). The 4.3.0 release includes
branding/accessibility, platform-hardening and storage changes whose manual
visual, PE-resource/installer and device validation remains pending.

The next maintenance release, **4.3.1**, is in release preparation. No
`v4.3.1` tag, published asset, checksum or fresh validation result exists yet.
Until publication, Debian/Fedora/OpenBSD/Arch/Artix/Homebrew source pins and
manifests retain the verified 4.3.0 source archive because no real 4.3.1
source digest exists yet. Do not use 4.2.0 checksums for 4.3.0 files, or reuse
4.2.0 or 4.3.0 checksums for 4.3.1 artifacts.

## Installing the stable release (4.3.0)

Read the [4.3.0 release notes](../releases/4.3.0.md) and
[changelog](https://github.com/daviduhden/openi2pd/blob/v4.3.0/CHANGELOG.md).
Choose a file for your platform and architecture from the
[4.3.0 downloads](https://github.com/daviduhden/openi2pd/releases/tag/v4.3.0).
Get `SHA256SUMS` and `SHA512SUMS` from the same release and verify any
detached signature against the expected signing identity. Compare the digest
of the downloaded file **before extraction** with the corresponding entry in
each list. For example, on Linux with the full set of assets in one directory:

```sh
sha256sum -c SHA256SUMS
sha512sum -c SHA512SUMS
```

For a single asset, run `sha256sum FILE` and `sha512sum FILE` with its actual
filename and compare both entries manually. On Windows use PowerShell
`Get-FileHash -Algorithm SHA256 -Path FILE` and repeat with `SHA512`. Stop on
any mismatch or missing entry. Compare the revision in the matching
`.BUILDINFO` file (for example,
`openi2pd-4.3.0-android-arm64-v8a.BUILDINFO`) with the
[tagged 4.3.0 commit](https://github.com/daviduhden/openi2pd/commit/089cd1795af0a3ed90bff25fcda3a1b0bda32d08).
The 4.3.0 upgrade path retains configuration and router, NTCP2 and SSU2 keys;
check application data and paused downloads separately. For the 4.2.0
update history, see the [4.2.0 release record](../releases/4.2.0.md).

### Upgrade and recovery

Keep the zero-length `i2pd.lock` file in the data directory. The daemon holds
it from initialization through final persistence. Never delete or replace it
while a process may be active. A custom AppArmor profile must permit locking
it. Stop older binaries first because they do not share this lock. Use a
private local filesystem with reliable locking.

If startup rejects missing or inconsistent keys, stop all writers and restore
a consistent private backup. Do not remove individual key files to force
regeneration. Legacy DSA or ElGamal migration can change the router identity.
Verify cryptographic provider support before upgrading.

1. Record the current version and package source. Stop transfers, stop the
   service cleanly and wait for its workers to finish. Keep only one writer
   for each data directory.
2. Back up the entire configuration, data directory and payloads privately.
   Preserve ownership and permissions. Include router and destination keys,
   torrent metadata, settings, resume data and address book files. Include
   the hashed I2PControl credential artifact `i2pcontrol.passwd` and opt-in
   `sybil-analysis/` files (`blocklist-sybil.txt` and
   `results/sybil-<epoch>.txt.gz`) when present; treat them as private
   secrets and never place them in logs, issues or package artifacts. On
   Windows the user data directory is `%APPDATA%\i2pd`. Record Android
   provider access separately; copying a URI grants no access.
3. Upgrade the matching daemon, libraries, tools and TUI together. On
   Debian/Devuan/Ubuntu retain local conffiles and install the matching
   `i2pd-tui` package. On Arch/Artix use matching `openi2pd` split packages,
   merge `.pacnew` files and keep `.pacsave` backups. On Fedora preserve
   `%config(noreplace)` files under `/etc/i2pd` and upgrade matching
   `i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd-selinux` and `i2pd-doc`
   subpackages together. On Windows check runtime DLLs, the compiled
   `openi2pd.chm` and preserved `%APPDATA%\i2pd` configuration; the release
   helper does not package `i2pdctl` or a Perl runtime. Android upgrades
   require the same package `dev.uhden.i2pd`, the same production signing
   identity and an increasing version code. The signed 4.2.0 arm64-v8a code
   is `4020003`; the published 4.3.0 code is `4030003`; the 4.3.1 candidate
   targets `4030103` (base `4030100`).
4. Verify `i2pd --version`, service startup, the existing router identity,
   configured clients, tunnel health and storage access. Recheck incomplete
   payloads before resuming uploads. Never disclose key material in reports.
5. On failure, stop the new service before restoring the complete private
   snapshot and matching previous binaries. Keep modified payloads separate
   until their integrity is checked. Avoid purge or app data deletion.

## Supported platforms

| Platform | Installation path |
|---|---|
| Debian, Devuan, Ubuntu | [DEB downloads and local builds](#debian-devuan-and-ubuntu); select the service manager installed on the host. |
| Fedora | [RPM downloads and local builds](#fedora-rpm), including optional SELinux policy. |
| Fedora Atomic, Secureblue and bootc | [Deployment options](#fedora-atomic-and-bootc); verify the booted deployment separately. |
| Arch and Artix | [Pacman downloads and recipes](#arch-linux-and-artix-linux); select the correct init package. |
| Gentoo, Nix, NixOS, GNU Guix and Guix System | [Experimental local templates](#gentoo-nixnixos-and-gnu-guix-templates); review dependencies before building. |
| Homebrew on Linux | [Tap formula](#linux-homebrew-linuxbrew) built from source. |
| OpenBSD | [amd64 archive, source build and local port template](#openbsd). |
| Windows | [Release ZIP or source build](#windows); check architecture and runtime DLLs. |
| Android | [Signed arm64-v8a APK or source build](#android). |
| Docker | [Local image](#docker); preserve the data volume. |

Check the [compatibility matrix](../packaging/COMPATIBILITY.md) for package and
service status on each distribution.

macOS, FreeBSD, NetBSD and Solaris are **not supported** release platforms.
The [experimental source builds](../development/README.md#experimental-unix-ports)
cover FreeBSD, NetBSD and macOS; the `daviduhden/homebrew-openi2pd` tap is
Linux-only. On macOS, the Homebrew core `i2pd` formula installs PurpleI2P
i2pd. Read [FreeBSD](../packaging/FREEBSD.md),
[NetBSD](../packaging/NETBSD.md) and [macOS](../packaging/MACOS.md) notes for
their service and isolation limits.

## Building from source

Read [build requirements](../devs/building/requirements.md) and choose the
target guide:

- [Linux and OpenBSD](../devs/building/unix.md)
- [Windows](../devs/building/windows.md)
- [Android](../devs/building/android.md)
- [Cross compilation](../devs/building/cross.md) (experimental, not a validated
  platform)

The build uses CMake/Ninja and requires C++23 (GCC 13+, Clang 17+ or MSVC
19.35+). The POSIX `make` front-end delegates to CMake and does not require
GNU make. The daemon, TUI, tools, documentation and `Service` installation
components are selected independently; see
[CMake and POSIX Make](../build-system.md) and
[Service management](../service-management.md#cmake-install-selection).

```sh
cmake -S build -B build-output -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_SYSCONFDIR=/etc
cmake --build build-output --parallel
sudo cmake --install build-output --prefix /usr
```

Release archives are published on the
[OpenI2Pd releases page](https://github.com/daviduhden/openi2pd/releases).
Linux and OpenBSD archives require their documented system libraries unless
using the static Linux build; verify checksums and `.BUILDINFO` before
upgrading. Service definitions install separately through the `Service`
component and must match the chosen init system and install paths.

## Windows

Build with the [Windows guide](../devs/building/windows.md) or use the
published Windows x86_64 release `.zip` (Windows 10 or newer), which includes
runtime DLLs and `openi2pd.chm`. The x86 source-build path remains documented,
but x86 is not a maintained release artifact. Windows XP is not supported by
the C++23 toolchain and current dependencies.

The optional TUI is built as `i2pd-tui.exe` next to `i2pd.exe` and uses a
local named pipe; it does not need ncurses or a network port. See
[TUI on Windows](../TUI-WINDOWS.md) for terminal, service-account and DACL
requirements and [Windows packaging](../packaging/WINDOWS.md) for the
compiled manual, runtime DLL/licence staging, `%APPDATA%\i2pd` preservation,
upgrade/uninstall checklist and the fact that the release helper does not
package `i2pdctl` or a Perl runtime.

Optional native Windows mail/IRC clients can be built separately from source
with `-DI2PD_BUILD_MAIL=ON -DI2PD_BUILD_IRC=ON`. They are source-reviewed
only, are not staged by the release helper and require manual Windows
compilation and runtime validation before use. The 4.3.0 build and
installer sources attach per-executable `VERSIONINFO`/icon resources with
an interim `Win32/openi2pd.ico` resource fallback and add conditional
Mail/IRC Start menu shortcuts whose shortcut icon falls back to `i2pd.exe`;
distinct `Win32/openi2pd-{tui,mail,irc}.ico` files remain pending
generation and Windows validation. See the
[Windows platform page](../platforms/windows.md),
[mail](mail/windows.md) and [IRC](irc/windows.md) guides. ReactOS is
experimental only and FreeDOS is blocked; see
[component compatibility](../platforms/compatibility.md).

## Android

For an existing installation, use the latest published signed
`openi2pd-4.3.0-android-arm64-v8a.apk`. It supports Android 10 (API 29) or
later on `arm64-v8a` devices, uses application ID `dev.uhden.i2pd`, and has
version code `4030003` (base `4030000`, arm64-v8a split `4030003`). The 4.3.1
candidate targets versionName `4.3.1` and version code `4030103` (base
`4030100`, arm64-v8a split `4030103`); `openi2pd-4.3.1-android-arm64-v8a.apk`
is not yet published or validated. Check the package ID and
[signing identity](../android-release-signing.md) before installing over a
previous version. If Android rejects an update, keep the installed app and
its data while investigating the mismatch. Older apps with different IDs
have separate storage and are not update paths.

The release defaults new router data to app-internal storage and performs a
one-time validated migration from a legacy external app directory; back up
router keys before clearing app storage, keep the existing installation until
About reports a verified status, and treat unsafe or conflicting trees as
fail-closed. Device migration, shortcut and appearance rendering validation
remain pending. Do not use 4.2.0 or 4.3.0 checksums or signatures for 4.3.1
candidate builds.

Build the integrated Android app from `android/` with OpenJDK 25, Android SDK
platform 37, Build Tools 37.0.0, the pinned CMake version and NDK r30 LTS+.
See the [Android build guide](../devs/building/android.md) and
[Android modernization](../android-modernization.md). The upstream F-Droid
package has a different application ID and is not an update path for this
fork.

## Linux

Build from source using the [Unix guide](../devs/building/unix.md), or use
the maintained Debian/Devuan/Ubuntu, Arch/Artix, Fedora RPM, Fedora
Atomic/bootc or Linux Homebrew recipes, or the local Gentoo/Nix/NixOS/GNU
Guix templates. Check the [packaging overview](../packaging/README.md) and
[compatibility matrix](../packaging/COMPATIBILITY.md) for status. Native
service definitions are available for systemd, GNU Shepherd, OpenRC, runit,
s6/s6-rc, SysVinit and dinit (minimum dinit 0.19), selected at install time
with the CMake `Service` component for the selected manager; the Artix
`openi2pd-dinit` package also supplies `/etc/dinit.d/i2pd`. See
[Service management](../service-management.md) and
[Init systems](../packaging/INIT-SYSTEMS.md) for enabling, start/stop, status,
reload, logging and hardening notes. The TUI is an interactive client, not a
service.

### Debian, Devuan and Ubuntu

The maintained `debian/` package set is shared by Debian, Devuan and Ubuntu
and provides `i2pd` (router, configuration, service definitions, man pages
and native tools) and `i2pd-tui` (interactive ncurses client plus desktop
launcher/icons). Choose the amd64 files with the matching distribution and
release suffix before `.deb`. Install both with `sudo apt install` using local
paths prefixed with `./`. The separate `linux-all` package is a static build;
avoid installing it alongside the regular packages.

The published 4.3.0 packages use revision `4.3.0-1`; the earlier 4.2.0
packages use `4.2.0-1`. For a local build from the 4.3.1 source tree
(candidate, not yet published):

```sh
dpkg-buildpackage -us -uc -b
sudo apt install ../i2pd_4.3.1-1_amd64.deb ../i2pd-tui_4.3.1-1_amd64.deb
dpkg -L i2pd
dpkg -L i2pd-tui
```

Build from the matching release source if you need older artifacts. The TUI
socket is mode 0600 and peer-checked against the daemon account, so run
`i2pd-tui --service` as the `i2pd` service account (for example with
`sudo -u i2pd i2pd-tui --service`) or configure a socket with matching
ownership. The package installs both a systemd unit and a SysV init script.
On a systemd host the `service` command reaches the same unit; on a SysV-only
host (Devuan) it runs the init script. Do not enable both independently. On
Devuan enable through SysVinit (`sudo update-rc.d i2pd defaults`,
`sudo service i2pd start`); OpenRC/runit definitions are optional manual
installations.

Configuration files such as `/etc/i2pd/i2pd.conf`,
`/etc/i2pd/tunnels.conf` and `/etc/default/i2pd` are conffiles, so local
edits survive upgrades. `apt remove` keeps data and conffiles; `apt purge`
removes package-owned configuration files, package-owned empty directories,
keys and logs while preserving administrator-added files under `/etc/i2pd`. A
pre-existing real `/var/lib/i2pd/certificates` directory is moved to a
collision-safe `certificates.dpkg-old*` name before the packaged compatibility
symlink is installed. Local builds honor `DEB_BUILD_OPTIONS=parallel=N`,
`noopt` and `nodoc`. The packaged `/etc/i2pd/subscriptions.txt` is a sample,
not the daemon's live subscription path unless configured explicitly. See
[Debian packages](../packaging/DEBIAN.md), [Devuan packages](../packaging/DEVUAN.md),
[Ubuntu packages](../packaging/UBUNTU.md) and
[Debian and Ubuntu service management](../service-management.md#debian-and-ubuntu)
for package, conffile, purge, TUI-socket and coexistence details.

Distribution packages named `i2pd` in Debian/Ubuntu/Arch/Artix/Gentoo/Void
and other archives generally track upstream PurpleI2P, not this fork. Their
packages may lack the C++23 changes, local TUI, native torrent console and
fork-specific security work, and must not be installed over openi2pd packages
that own the same paths. The old third-party Debian repository, Ubuntu PPA,
Fedora COPR and Flathub application are not maintained OpenI2Pd release
channels; the maintained `debian/` and `contrib/rpm/` recipes are separate.

### AppArmor on Debian, Devuan and Ubuntu

The Debian packages install the router profile with `i2pd` and the
[`contrib/apparmor/usr.bin.i2pd-tui`](https://github.com/daviduhden/openi2pd/blob/main/contrib/apparmor/usr.bin.i2pd-tui)
profile with `i2pd-tui` through `dh_apparmor` (`apparmor` is optional/Suggests).
Enforcing-mode behavior depends on the host kernel and must be verified on the
target system. The router profile allows anchored worker re-exec (`mixr`) in
the same profile without separate per-worker AppArmor hats; see
[AppArmor profiles](../packaging/APPARMOR.md) for paths, local includes,
enforcing verification and why complain/unconfined workarounds are not
allowed. Add site-specific paths to
`/etc/apparmor.d/local/usr.bin.i2pd`. Do not disable enforcement to work
around a path or ownership error.

### Arch Linux and Artix Linux

Arch and Artix recipes live under `contrib/arch/` and `contrib/artix/` and use
`PKGBUILD`/`.SRCINFO` with `openi2pd` package names that provide/conflict with
upstream `i2pd`. The stable Arch/Artix recipes target the 4.3.1 source tree
for release preparation while their source pins remain on the verified 4.3.0
archive until publication; use the `openi2pd-git` variant to package a
reviewed `main` commit. For downloaded
packages, choose a single filename prefix matching your distribution and
service manager. Use `arch-` on Arch or one of `artix-openrc-`,
`artix-runit-`, `artix-s6-` and `artix-dinit-` on Artix. For example, install
the router and OpenRC service on Artix together:

```sh
sudo pacman -U ./artix-openrc-openi2pd-4.3.1-1-x86_64.pkg.tar.zst \
  ./artix-openrc-openi2pd-openrc-4.3.1-1-any.pkg.tar.zst
```

For a local stable build from the matching source checkout:

```sh
cd contrib/arch/openi2pd
makepkg --syncdeps --cleanbuild
sudo pacman -U ./openi2pd-4.3.1-1-x86_64.pkg.tar.zst
```

Regenerate `.SRCINFO` with `makepkg --printsrcinfo > .SRCINFO` after editing
`PKGBUILD`. On Arch, systemd/sysusers/tmpfiles integration creates the account
and private directories; enable explicitly with
`sudo systemctl enable --now i2pd`. On Artix install the matching
`openi2pd-openrc`, `openi2pd-runit`, `openi2pd-s6` or `openi2pd-dinit` variant
instead of assuming systemd, create the account/directories if the
variant/install script does not, and use the selected init's commands
(`rc-update add i2pd default` / `rc-service i2pd start`, `sv up i2pd`,
s6/s6-rc actions, or `dinitctl enable i2pd` / `dinitctl start i2pd`). Verify
exact package names in the checked-in `PKGBUILD`. Merge `.pacnew` files after
upgrades and keep `.pacsave` backups; `/etc/i2pd` is listed in `backup=()`. See
[Arch Linux packages](../packaging/ARCH.md),
[Artix Linux packages](../packaging/ARTIX.md) and
[Pacman package contract](../packaging/PACMAN.md).

### Fedora RPM

The maintained [`contrib/rpm/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/rpm)
recipes target Fedora 44, Fedora 45 and Rawhide and provide the `i2pd`,
`i2pd-tui`, `i2pd-tools`, `i2pd-selinux` and `i2pd-doc` subpackages. They
build with CMake/Ninja, keep configuration under `/etc/i2pd` with
`%config(noreplace)`, use declarative `sysusers.d`/`tmpfiles.d` account and
directory creation (`/usr/lib/sysusers.d/i2pd.conf` and
`/usr/lib/tmpfiles.d/i2pd.conf`), avoid package-owned `/var` payload or
service start on install, and run unit-labeled tests in `%check`. Select RPMs
for the same Fedora release and architecture. Include the matching policy
package on systems with `selinux-policy-targeted`. For the published 4.3.0
release on Fedora 45 x86_64, for example:

```sh
sudo dnf install ./i2pd-4.3.0-1.fc45.x86_64.rpm \
  ./i2pd-selinux-4.3.0-1.fc45.noarch.rpm
```

The 4.3.1 spec targets Fedora 44, 45 and Rawhide; before publication its
source pin and tracked checksum manifest remain on the verified `v4.3.0`
source archive because no real 4.3.1 source digest exists yet. For a source
build use `rpmbuild` or Mock as described in
[Fedora RPM packages](../packaging/FEDORA.md). Confirm the policy loads on the
target machine before relying on SELinux confinement. Installation does not
enable `i2pd.service`; enable it explicitly after verifying configuration and
SELinux status.

### Fedora Atomic and bootc

The same package split is designed for Fedora Atomic variants (Silverblue,
Kinoite, Sway Atomic, Budgie Atomic, CoreOS, Universal Blue and Secureblue)
and bootc images. No runtime writes under `/usr` (and no hand-authored
`/usr/etc` defaults) are permitted: install RPMs with `rpm-ostree` or bake
them into a bootc Containerfile, then reboot into the new deployment.
`/etc/i2pd` follows the ostree/bootc three-way merge and may be transient in
`etc.transient` deployments; `/var/lib/i2pd` state persists across
deployments. Verify rollback and state preservation on the target system. See
[Fedora Atomic and bootc](../packaging/FEDORA-ATOMIC.md) for commands,
SELinux relabeling and rollback limits.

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
brew tap daviduhden/openi2pd
brew install daviduhden/openi2pd/openi2pd
```

The tap formula builds from the release source archive with CMake/Ninja and
Homebrew dependencies, keeps configuration under prefix `etc/i2pd` and
state/logs under prefix `var`, and manages the router as a logged-in user
service through `brew services`. macOS Apple Silicon/Intel is not supported by
OpenI2Pd and no macOS bottles are built; use the upstream core `i2pd` formula
on macOS instead. On Linux, plan for a source build. The formula conflicts with
the core `i2pd` formula. See [Homebrew on Linux](../packaging/HOMEBREW.md) for
paths, service semantics, bottle status and troubleshooting.

### Gentoo, Nix/NixOS and GNU Guix templates

Local experimental templates live under `contrib/gentoo/`, `contrib/nix/` and
`contrib/guix/`. They require local integration and are not release packages.
The Gentoo ebuild uses EAPI 8, CMake/Ninja, `KEYWORDS=""`, a `!net-vpn/i2pd`
blocker and one service selection (OpenRC default, systemd via USE) with no
checked-in Manifest or checksum; verify the release archive and generate a
local Manifest on a Gentoo host. The Nix template takes `src`/`version`
parameters, sets `WITH_LIBRARY=OFF`, owns no `/etc` or `/var` paths and
provides a disabled-by-default `services.openi2pd` module for `i2pd.service`
with `KillSignal=SIGINT`, `KillMode=mixed` and `TimeoutStopSec=660`. The Guix
template uses `cmake-build-system`/Ninja and a `shepherd-root-service-type`
service with `SIGINT`/660-second grace and a process-group stop caveat. All
preserve the `i2pd` account, service and paths and must not be installed or
enabled alongside upstream `i2pd`; read
[Gentoo Linux](../packaging/GENTOO.md), [Nix and NixOS](../packaging/NIX.md)
and [GNU Guix](../packaging/GUIX.md) before using them.

## OpenBSD

On amd64, the latest published archive is
`openi2pd-4.3.0-openbsd-amd64.tar.gz` for OpenBSD 8.0. The 4.3.1 candidate
targets `openi2pd-4.3.1-openbsd-amd64.tar.gz` for the same platform; it is
not yet published or validated. Build
from source with the [Unix guide](../devs/building/unix.md), or use the local
service files and sandbox notes in `contrib/openbsd/`. The upstream `net/i2pd`
port is separate from this fork, and the OpenI2Pd port template under
`contrib/openbsd/port/` is not published or validated. The PLIST packages
`share/examples/var/i2pd/subscriptions.txt` as a root-owned read-only sample;
the `_i2pd`-owned `/var/i2pd` directory is mode `0700` and supplies
write/atomic-replace authority for live runtime files. See the
[OpenBSD validation notes](../security/openbsd-validation.md) for
pledge/unveil, TUI socket, pidfile and SIGHUP/SIGUSR1 checks that must be
performed on a real OpenBSD host.

## Docker

Build a local image from [`contrib/docker/Dockerfile`](https://github.com/daviduhden/openi2pd/blob/main/contrib/docker/Dockerfile);
no prebuilt image is required. The runtime image creates a dedicated `i2pd`
group and unprivileged `i2pd` account, owns a private `0700`
`/home/i2pd/data` volume and keeps the baked image configuration
root-owned and read-only. The entrypoint sets `umask 077`, changes to
`DATA_DIR`, links the read-only certificate tree into the persisted volume,
prepends `DEFAULT_ARGS` and `exec`s the router as PID 1; keys, netDb and
torrent state persist only while the volume is kept. The container
configuration disables the TUI socket because there is no terminal, and
`docker stop` sends `SIGTERM` (the prompt stop) with Docker's default
timeout; request the 600-second transit drain with `docker kill --signal=INT`
and a stop timeout of at least 660 seconds. There is no HTTP administrative
console; use the native `i2pd-tui` client over its private local IPC channel
only if you configured and secured it.

## Verifying an installation

The binary is still named `i2pd`:

```sh
i2pd --version
i2pd --help
```

For a user process, data is stored in `~/.i2pd` on Linux and OpenBSD. With
`--service`, OpenBSD uses `/var/i2pd`, while Linux uses `/var/lib/i2pd`.
`--datadir` overrides these defaults. Windows uses the `%APPDATA%\i2pd`
application data folder. Android uses an app-specific `open-i2pd` directory.
Finish with [running the router](run.md) or
[service administration](../administration/README.md).

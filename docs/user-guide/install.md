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

## Installing the stable release (4.0.0)

The current stable release is openi2pd 4.0.0. Read the
[historical 4.0.0 readiness register](../release/4.0.0-readiness.md) and
[changelog](../../CHANGELOG.md) first. Select the correct platform and
architecture from the
[release assets](https://github.com/daviduhden/openi2pd/releases/tag/v4.0.0),
verify the published signature against the expected identity when a signature
is provided and run `sha256sum -c SHA256SUMS` in the extracted bundle
directory. Compare each bundle's BUILDINFO with the validated main commit.
Never install an unsigned Android build over an existing app or replace the
production signing certificate.

## 4.1.0 candidate in preparation

The repository product version is 4.1.0, a hardening and stability candidate
on the 4.0.0 baseline. Candidate validation is tracked in the
[4.1.0 readiness register](../release/4.1.0-readiness.md); no `v4.1.0` tag,
release or artifact exists until the exact candidate passes manual validation
and is published. The [4.1.0 release notes](../../RELEASE.md) and
[change summary](../../CHANGELOG.md) describe the planned release.

When the release is published, select the matching platform and architecture
from the [openi2pd releases page](https://github.com/daviduhden/openi2pd/releases/tag/v4.1.0),
compare each bundle's BUILDINFO with the tagged commit, and verify the
aggregate checksum manifests generated during release assembly from the exact
validated downloaded artifacts: `sha256sum -c SHA256SUMS` and
`sha512sum -c SHA512SUMS`. Build workflows emit per-bundle `SHA256SUMS`
records only; the aggregate manifests accompany the assembled release assets.
Never install an unsigned Android build over an existing app or replace the
production signing certificate.

The planned 4.1.0 upgrade from 4.0.0 preserves the existing configuration,
router and destination keys, netDb data, tunnel definitions and I2PSnark
metadata/settings/resume data; no format migration is required. The
zero-length `i2pd.lock` file remains in use. Android 4.1.0 keeps
applicationId `dev.uhden.i2pd` and the production signing certificate; the
arm64-v8a production APK uses versionName `4.1.0` and versionCode `4010003`
(up from `4000003` in 4.0.0), with Java/AIDL/JNI namespace
`dev.uhden.i2pd.router`. Existing app data and Intent vocabulary remain
compatible; Android upgrades still require the same signing identity and an
increasing version code. Version 4.0.0 remains the current stable release
until 4.1.0 is published.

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
   Record Android provider access separately. Copying a URI grants no access.
3. Upgrade the matching daemon, libraries, tools and TUI together.
   On Debian retain local conffiles and install the matching `i2pd-tui`
   package. On Windows check runtime DLLs and offline help. Android upgrades
   require the same package `dev.uhden.i2pd`, the same production signing
   identity and an increasing version code; 4.1.0 arm64 uses versionCode
   `4010003` over 4.0.0's `4000003`.
4. Verify `i2pd --version`, service startup, the existing router identity,
   configured clients, tunnel health and storage access. Recheck incomplete
   payloads before resuming uploads. Never disclose key material in reports.
5. On failure, stop the new service before restoring the complete private
   snapshot and matching previous binaries. Keep modified payloads separate
   until their integrity is checked. Avoid purge or app data deletion.

## Supported platforms

| Platform | Supported installation path |
|---|---|
| Linux | Build from source; native service definitions and the maintained `debian/` or `contrib/rpm/` recipes |
| OpenBSD | Build from source or use the local `contrib/openbsd/` service recipe |
| Windows | Build with CMake/MSVC or MSYS2/Clang64, or use a fork release artifact |
| Android | Build the integrated app under `android/` with OpenJDK 25 |
| Docker | Build the local image from `contrib/docker/Dockerfile` |

macOS, FreeBSD and Solaris are **not supported** by the CMake entry point,
which rejects them before configuring targets. Use upstream i2pd for those
platforms; do not treat upstream packages as openi2pd binaries.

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
requirements. The manual Windows CI lane exercises the build and tests; full
offline installer/upgrade validation remains a release-readiness item.

## Android

Build the integrated Android app from `android/` with OpenJDK 25, Android SDK
platform 37, Build Tools 37.0.0 and NDK r30 LTS+. See
[Android app](../devs/building/android.md) and
[Android modernization](../android-modernization.md). The upstream F-Droid
package has a different application ID and is not an update path for this fork.

## Linux

Build from source using the [Unix guide](../devs/building/unix.md), or use the
maintained Debian/RPM packaging recipes. Native service definitions are
available for systemd, GNU Shepherd, OpenRC, runit, s6/s6-rc and SysVinit, and
are selected at install time with the CMake `Service` component. See
[Service management](../service-management.md) for enabling, start/stop,
status, reload, logging and hardening notes. The TUI is an interactive client,
not a service.

### Debian and Ubuntu

The maintained `debian/` package set provides `i2pd` (router, configuration,
service definitions, man pages and native tools) and `i2pd-tui` (interactive
ncurses client plus its desktop launcher/icons). It builds with debhelper,
CMake and Ninja:

```sh
sudo apt install i2pd i2pd-tui
dpkg -L i2pd
dpkg -L i2pd-tui
systemctl status i2pd
service i2pd status
```

The TUI socket is mode 0600 and peer-checked against the daemon account, so run
`i2pd-tui --service` as the `i2pd` service account (for example with
`sudo -u i2pd i2pd-tui --service`) or configure a socket with matching
ownership. The package installs both a systemd unit and a SysV init script. On a systemd
host the `service` command reaches the same unit; on a SysV-only host it runs
the init script. Do not enable both independently. Configuration files such as
`/etc/i2pd/i2pd.conf`, `/etc/i2pd/tunnels.conf` and `/etc/default/i2pd` are
conffiles, so local edits survive upgrades. `apt remove` keeps data and
conffiles; `apt purge` deletes the configuration, keys and logs. See
[Debian and Ubuntu service management](../service-management.md#debian-and-ubuntu)
for package, conffile, purge, TUI-socket and coexistence details.

Distribution packages named `i2pd` (Arch, Gentoo, Debian/Ubuntu, Void and
others) generally track the upstream PurpleI2P source, not this fork. They may
lack the C++23 changes, local TUI, native torrent console and fork-specific
security work. Use them only if you intentionally want upstream i2pd. The old
third-party Debian repository, Ubuntu PPA, Fedora COPR and Flathub application
are likewise not maintained as openi2pd release channels.

## OpenBSD

Build from source with the [Unix guide](../devs/building/unix.md), or use the
local service files and sandbox notes in `contrib/openbsd/`. The upstream
`net/i2pd` port is separate from this fork. See the
[OpenBSD validation checklist](../security/openbsd-validation.md) for the
pledge/unveil, TUI socket, pidfile and SIGHUP/SIGUSR1 evidence that must be
collected on a real OpenBSD host.

## Docker

Build a local image from `contrib/docker/Dockerfile`; no prebuilt upstream image
is required. The container configuration disables the TUI socket because there
is no terminal. The HTTP administrative console has been removed; use the
native `i2pd-tui` client over its local IPC channel for status and administration.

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

<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/UBUNTU.

Documents Ubuntu compatibility of the common Debian source package,
AppArmor/systemd defaults, debug-symbol naming and repository limits.
-->

# Ubuntu packages

Ubuntu uses the common Debian source package in [`debian/`](../../debian);
there is no `ubuntu/` overlay. The package names, split, binary names,
configuration and state paths are the same as in
[Debian packages](DEBIAN.md): `i2pd` plus the separate `i2pd-tui` package.

The packaging is **Implemented / static** and **Pending CI compilation**
and **Pending CI tests** for the current revision. No Ubuntu package,
PPA, Launchpad project or apt repository is configured or published. The
published openi2pd 4.1.0 artifacts remain the historical validated release
set; the product version remains 4.1.0.

## Ubuntu releases and toolchain notes

The packaging CI uses an Ubuntu 24.04 runner (`ubuntu-latest`) for the
Debian job, and the Linux compiler matrix uses an Ubuntu 24.04 container.
Static distribution metadata for relevant releases is:

| Ubuntu release | Default g++ | debhelper | CMake | Boost | Notes |
|---|---|---|---|---|---|
| 24.04 Noble LTS | 13.2 | 13.14.1 | 3.28.3 | 1.83 | Meets the declared compiler/CMake/Boost.JSON/URL floors; used by the manual packaging runner. |
| 26.04 Resolute LTS | 15.2 | 13.31 | 4.2.3 | 1.90 | Toolchain floors appear satisfied; package availability and actual build validation are pending. |
| 26.10 Stonking | 15.2 | 14.5 | 4.3.4 | not verified | debhelper 14.5 is present; actual behavior of compat level 13 with that debhelper and package availability are pending investigation. |

These versions are static research recorded in
[`debian/README.source`](../../debian/README.source) and must be confirmed in
a clean target container before relying on them. Static package-index
research records that Ubuntu keeps `debhelper`, CMake, `libssl-dev`,
`libncurses-dev`, `zlib1g-dev`, `libminiupnpc-dev` and
`libboost-program-options-dev` in `main`, while `libboost-json-dev`,
`libboost-url-dev`, `ninja-build`, `dh-apparmor` and `clang` (when selected
instead of GCC) are in `universe`. Builds therefore need the standard
Ubuntu `universe` component enabled; no PPA, external apt source, vendored
dependency or pinned version is added. Actual package availability and
builds remain **pending manual CI**; verify with `apt-cache policy` and a
clean build in the target container.

The package keeps `debhelper-compat (= 13)`; Ubuntu 26.10 and Debian
testing/unstable ship debhelper 14.5, while Debian 13 and Ubuntu 24.04 ship
13.x. Compatibility level 14 adds `dh_installsysusers` to the default
sequence. `debian/rules` invokes `dh_installsysusers --no-scripts`
explicitly (with a direct-install fallback) and does not use
`dh-sequence-installsysusers` as a Build-Depends; do not raise the
compatibility level without verifying generated maintainer scripts on every
target release. Ubuntu 22.04 and earlier are not claimed; their default
toolchains (for example GCC 11 on 22.04) do not meet the declared
GCC 13/Clang 17 C++23 and Boost.JSON/URL floors without a separate
backport path.

The prepared manual `debian-derivatives.yml` matrix currently builds
Ubuntu 24.04 and 26.10 containers from a deterministic archive and runs
package/lintian/install/remove/purge checks; Ubuntu 26.04 is listed as a
supported baseline in `debian/README.source` but has no separate matrix row
in that workflow yet. No Ubuntu run result exists for this revision.

## AppArmor and systemd defaults

Ubuntu enables AppArmor and systemd by default, so the common package's
`dh_apparmor` integration and systemd unit are active on a normal Ubuntu
installation. The router AppArmor profile is installed as
`/etc/apparmor.d/usr.bin.i2pd` with a local include
`/etc/apparmor.d/local/usr.bin.i2pd`; the maintained
`contrib/apparmor/usr.bin.i2pd-tui` profile is intended for the TUI client
and its package integration must be reviewed with the common manifests.
The systemd unit uses the same `Type=exec`, `KillMode=mixed`,
`KillSignal=SIGINT`, `TimeoutStopSec=660`, `User=i2pd`, directory and
sandbox settings as on Debian; the SysV script remains installed as a
fallback. See [AppArmor profiles](APPARMOR.md) and
[Service management](../service-management.md).

Ubuntu's `unattended-upgrades` and phased apt updates manage system packages
from Ubuntu repositories; they do not upgrade a locally installed openi2pd
package unless a package source is configured, and no such source exists.
Local `.deb` upgrades must be performed explicitly and paired with the
matching `i2pd-tui` version.

## `.ddeb` debug symbols and build differences

Ubuntu's `dh_strip`/`dh_dwz` normally emit debug-symbol packages with the
`.ddeb` suffix (`i2pd-dbgsym_*.ddeb`, `i2pd-tui-dbgsym_*.ddeb`), whereas
Debian emits `i2pd-dbgsym_*.deb` / `i2pd-tui-dbgsym_*.deb`. The manual
`packaging.yml` workflow collects both spellings into separate
`debian-debug-symbols` evidence and checks that both binaries have a
nonempty split-symbol archive when the build succeeds. The native rules
use `dh_dwz --no-dwz-multifile` so GNU alternate DWARF forms do not reach
`debugedit`; keep that setting unless a verified toolchain handles both
forms. Ubuntu's package policy also differs from Debian in its archive
components, APT phased update mechanics, `.ddeb` conventions, autopkgtest
runners and security update cadence; the shared source package follows the
Debian policy and must be revalidated per Ubuntu release.

## Conflicts with Ubuntu archive packages

Ubuntu may ship an upstream PurpleI2P `i2pd` package in its archive. It has
the same package name `i2pd` and may install the same `/usr/bin/i2pd`,
service and `/etc/i2pd` paths, so it is not an automatic update path for
openi2pd and the two packages must not be installed side by side. Before
installing a locally built openi2pd package, inspect the current state:

```sh
apt-cache policy i2pd i2pd-tui
dpkg -l i2pd i2pd-tui
dpkg -s i2pd 2>/dev/null | grep -E '^(Version|Maintainer|Homepage):'
```

Stop the existing router, back up `/etc/i2pd` and `/var/lib/i2pd` privately,
remove the conflicting distribution package only after reviewing its
service and conffiles, then install the matching local openi2pd `.deb`
files. Do not add an Ubuntu archive version as openi2pd support evidence;
upstream packages do not provide the fork's C++23, TUI, torrent or security
changes.

## Build, install and validation limits

The local build and install commands are the common Debian ones:

```sh
dpkg-buildpackage -us -uc -b
sudo apt install ./i2pd_4.1.0-1_amd64.deb ./i2pd-tui_4.1.0-1_amd64.deb
sudo systemctl status i2pd
sudo service i2pd status
```

No PPA, Launchpad recipe, build farm or apt repository is published. Do
not upload packages, add a personal archive or instruct users to run
`add-apt-repository` for an unmaintained channel. Local installation must
verify checksums and package provenance.

Ubuntu build, lintian, autopkgtest, `.ddeb` retention, AppArmor enforcing
and service lifecycle validation remain **Pending CI** for the current
revision. The manual packaging job records Ubuntu 24.04 results only for
the revision it actually ran; the published 4.1.0 packaging validation does
not cover this new source packaging. See the
[compatibility matrix](COMPATIBILITY.md) for the per-release status.

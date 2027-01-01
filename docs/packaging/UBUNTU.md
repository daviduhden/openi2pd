<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/UBUNTU.

Documents Ubuntu compatibility of the common Debian source package,
AppArmor/systemd defaults, debug-symbol naming and repository limits.
-->

# Ubuntu packages

Ubuntu uses the common Debian source package in [`debian/`](https://github.com/daviduhden/openi2pd/tree/main/debian);
there is no `ubuntu/` overlay. The package names, split, binary names,
configuration and state paths are the same as in
[Debian packages](DEBIAN.md). The default build produces `i2pd` and a
separate `i2pd-tui` package. Development sources also support
[optional build profiles](DEBIAN.md#optional-build-profiles) for Mail and
IRC. Verify the selected build dependencies in your Ubuntu release.

Use local packages built for your Ubuntu release. The 4.3.1 packaging
preparation targets the `4.3.1-1` revision while `4.3.0-1` remains the
latest published revision. The project does not operate a PPA or apt
repository. Earlier container tests covered package operations and payload
checks. Booted service startup, upgrades and AppArmor enforcement still
require separate testing.

## Ubuntu releases and toolchain notes

The packaging CI uses an Ubuntu 24.04 runner (`ubuntu-latest`) for the
Debian job, and the Linux compiler matrix uses an Ubuntu 24.04 container.
Static distribution metadata for relevant releases is:

| Ubuntu release | Default g++ | debhelper | CMake | Boost | Notes |
|---|---|---|---|---|---|
| 24.04 Noble LTS | 13.2 | 13.14.1 | 3.28.3 | 1.83 | Meets the declared compiler/CMake/Boost.JSON/URL floors; used by the manual packaging runner and `debian-derivatives.yml`. |
| 26.04 Resolute LTS | 15.2 | 13.31 | 4.2.3 | 1.90 | Toolchain floors appear satisfied; `debian-derivatives.yml` now has a dedicated 26.04 matrix row with a verified image digest. |
| 26.10 Stonking | 15.2 | 14.5 | 4.3.4 | not recorded | debhelper 14.5 is present; the 4.3.0 Debian-derivatives run `53075190207` on `089cd1795` passed the container build/install checks (historical run `51612707008` on `79cf34a95`), while exact Boost version and compat-13 behavior should be re-verified on a fresh image. |

These versions are static research recorded in
[`debian/README.source`](https://github.com/daviduhden/openi2pd/blob/main/debian/README.source) and must be confirmed in
a clean target container before relying on them. Static package-index
research records that Ubuntu keeps `debhelper`, CMake, `libssl-dev`,
`libncurses-dev`, `zlib1g-dev`, `libminiupnpc-dev` and
`libboost-program-options-dev` in `main`, while `libboost-json-dev`,
`libboost-url-dev`, `ninja-build`, `dh-apparmor` and `clang` (when selected
instead of GCC) are in `universe`. Builds therefore need the standard
Ubuntu `universe` component enabled; no PPA, external apt source, vendored
dependency or pinned version is added. Package availability and builds
passed in the Ubuntu 24.04, 26.04 and 26.10 containers in the 4.3.0
Debian-derivatives run `53075190207` on `089cd1795` and historically in run
`51612707008` on `79cf34a95`; re-verify with `apt-cache policy` in a clean
target container when repository snapshots change.

The package keeps `debhelper-compat (= 13)`; Ubuntu 26.10 and Debian
testing/unstable ship debhelper 14.5, while Debian 13 and Ubuntu 24.04 ship
13.x. Compatibility level 14 adds `dh_installsysusers` to the default
sequence. `debian/rules` overrides `dh_installsysusers` to install the
static `debian/i2pd.sysusers` policy directly and keeps the
`dh-sequence-installsysusers` Build-Depends; the helper has no
`--no-scripts` option. `dh_installsystemd` uses its standard generated
snippets, and `override_dh_installtmpfiles` still installs the static
policy directly. Do not raise the compatibility level without verifying
generated maintainer scripts on every target release. Ubuntu 22.04 and
earlier are not claimed; their default toolchains (for example GCC 11 on
22.04) do not meet the declared GCC 13/Clang 17 C++23 and Boost.JSON/URL
floors without a separate backport path.

The prepared manual `debian-derivatives.yml` matrix builds Ubuntu 24.04,
26.04 and 26.10 containers from a deterministic archive, enables the
Ubuntu `universe` component, runs package/lintian/install/remove/purge
checks and requests autopkgtest; an optional `run_ubuntu_upgrade_lifecycle`
dispatch exercises the bumped Debian revision upgrade on Ubuntu 24.04.
Official Ubuntu images suppress `/usr/share/doc` and `/usr/share/man`
extraction through `/etc/dpkg/dpkg.cfg.d/excludes`; the disposable
validation container removes that list before installation so smoke checks
inspect the real payload. `debian/rules` also forces xz `.deb` members
(`dh_builddeb -- -Zxz`) because Ubuntu 26.10's lintian still rejects the
newer dpkg-deb zstd default. The derivative helper also replaces any
image-provided `/usr/sbin/policy-rc.d` with an executable script returning
101 and asserts that status before package operations so `invoke-rc.d`
cannot fall back to implicit service actions.

## AppArmor and systemd defaults

Ubuntu enables AppArmor and systemd by default, so the common package's
`dh_apparmor` integration and systemd unit are active on a normal Ubuntu
installation. The router AppArmor profile is installed as
`/etc/apparmor.d/usr.bin.i2pd` with a local include
`/etc/apparmor.d/local/usr.bin.i2pd`; the `i2pd-tui` package ships
`contrib/apparmor/usr.bin.i2pd-tui` as
`/etc/apparmor.d/usr.bin.i2pd-tui` and conditionally reloads it through
`dh_apparmor`. The systemd unit uses the same `Type=exec`, `KillMode=mixed`,
`KillSignal=SIGINT`, `TimeoutStopSec=660`, `User=i2pd`, directory and
sandbox settings as on Debian; the SysV script remains installed as a
fallback. See [AppArmor profiles](APPARMOR.md) and
[Service management](../service-management.md).

Ubuntu's `unattended-upgrades` and phased apt updates manage system packages
from Ubuntu repositories; they do not upgrade a locally installed OpenI2Pd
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
OpenI2Pd and the two packages must not be installed side by side. Before
installing a locally built OpenI2Pd package, inspect the current state:

```sh
apt-cache policy i2pd i2pd-tui
dpkg -l i2pd i2pd-tui
dpkg -s i2pd 2>/dev/null | grep -E '^(Version|Maintainer|Homepage):'
```

Stop the existing router, back up `/etc/i2pd` and `/var/lib/i2pd` privately,
remove the conflicting distribution package only after reviewing its
service and conffiles, then install the matching local OpenI2Pd `.deb`
files. Do not add an Ubuntu archive version as OpenI2Pd support evidence;
upstream packages do not provide the fork's C++23, TUI, torrent or security
changes.

## Build, install and validation limits

The local build and install commands are the common Debian ones:

```sh
dpkg-buildpackage -us -uc -b
sudo apt install ./i2pd_4.3.1-1_amd64.deb ./i2pd-tui_4.3.1-1_amd64.deb
sudo systemctl status i2pd
sudo service i2pd status
```

No PPA, Launchpad recipe, build farm or apt repository is published. Do
not upload packages, add a personal archive or instruct users to run
`add-apt-repository` for an unmaintained channel. Local installation must
verify checksums and package provenance.

The 4.3.0 Debian-derivatives run `53075190207` on `089cd1795` passed the
Ubuntu 24.04/26.04/26.10 build/install/reinstall/remove/purge checks;
historical run `51612707008` on `79cf34a95` recorded the earlier results.
The 4.3.0 packaging run `53075788053` on `089cd1795` passed the Debian/Ubuntu
package job, while the opt-in Ubuntu upgrade lifecycle was skipped. Ubuntu
upgrades, AppArmor enforcement and service startup still require separate
testing. See the
[compatibility matrix](COMPATIBILITY.md) for the per-release status.

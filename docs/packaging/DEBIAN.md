<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/DEBIAN.

Documents the common Debian source package, its package split,
maintainer scripts, build flags, service integration and validation.
-->

# Debian packages

The common Debian source package lives in [`debian/`](../../debian). It is
shared by Debian, [Devuan](DEVUAN.md) and [Ubuntu](UBUNTU.md); there is no
separate distribution overlay directory. The package builds with
debhelper, CMake and Ninja and produces the `i2pd` daemon package and the
separate `i2pd-tui` client package.

This packaging is **Implemented / static**; historical manual runs
`51612650351` (Debian packages) and `51612707008` (Debian/Devuan/Ubuntu
derivative containers and Debian stable upgrade lifecycle) on `79cf34a95`
passed package build, lintian/autopkgtest checks where executed, install,
reinstall, smoke, remove/purge and the Debian upgrade lifecycle for the
earlier metadata revision. The current metadata corrections (stand-alone
Apache-2.0 paragraph, obsolete `Testsuite` field removal, Maintainer/changelog
identity alignment, Boost 1.81 program_options floor, NEWS upgrade fixture
and policy-rc.d assertion) remain **Pending CI compilation** and **Pending
CI tests** until a fresh manual dispatch passes. Service start,
AppArmor/SELinux enforcing, Ubuntu upgrade lifecycle and host piuparts lanes
were skipped or not selected and remain **Pending CI**. No Debian repository,
apt archive or Launchpad/PPA channel is configured or published by this
repository. The published openi2pd 4.1.0 release assets remain the validated
historical release set; see the
[4.1.0 readiness register](../release/4.1.0-readiness.md). The existing
product version under review is 4.2.0 and the Debian packaging revision is
`4.2.0-1`; these packaging files do not create a new upstream release.

## Source format and build dependencies

[`debian/source/format`](../../debian/source/format) is `3.0 (quilt)`, a
non-native Debian source format. A source-package build therefore needs the
corresponding upstream orig tarball beside the packaging tree; a binary-only
build from the checked-out tree runs `dpkg-buildpackage` with `-b` and does
not require an orig tarball. The separate static Debian bundle under
`contrib/static/debian/` is a native `3.0 (native)` source package with its
own manifests and maintainer scripts; do not merge the two trees.

[`debian/control`](../../debian/control) declares:

- `Build-Depends`: `debhelper-compat (= 13)`, `dh-apparmor`,
  `dh-sequence-installsysusers`, `cmake (>= 3.24)`, `ninja-build`,
  `g++ (>= 13) | clang (>= 17)`, `libboost-program-options-dev (>= 1.81)`,
  `libboost-json-dev (>= 1.81)`, `libboost-url-dev (>= 1.81)`,
  `libminiupnpc-dev (>= 2.2.6)`, `libssl-dev (>= 3.0.2)`,
  `libncurses-dev` and `zlib1g-dev`. The program_options floor matches the
  Boost 1.81 code path used by this package's default torrent-enabled build.
  `dh-sequence-installsysusers` enables
  the compat-13 sysusers helper; `debian/rules` overrides
  `dh_installsysusers` and installs `debian/i2pd.sysusers` directly as
  `/usr/lib/sysusers.d/i2pd.conf` because the helper has no `--no-scripts`
  option. This avoids a generated `systemd-sysusers` maintainer snippet or
  dependency while still shipping the policy.
- `Standards-Version: 4.7.4`, `Rules-Requires-Root: no`, `Pre-Depends:
  ${misc:Pre-Depends}, init-system-helpers (>= 1.54~)` and `Depends:
  ${shlibs:Depends}, ${misc:Depends}, ${perl:Depends}, adduser` on `i2pd`.
  The obsolete `Testsuite: autopkgtest` field is not used; DEP-8 metadata
  lives in `debian/tests/control` (`Tests: smoke`), which the static
  inventory checker validates instead.
- `i2pd-tui` depends on the exact `i2pd (= ${binary:Version})`, suggests
  `apparmor`, and declares `Breaks: i2pd (<< 2.61.0-3)` and `Replaces: i2pd
  (<< 2.61.0-3)` for the historical move of `/usr/bin/i2pd-tui` and its
  desktop assets out of the daemon package.
- `Recommends: ca-certificates, logrotate, openssl` and `Suggests: apparmor,
  i2pd-tui, libio-socket-ssl-perl` on the daemon package.

The source-package compatibility notes (supported releases, Ubuntu
`main`/`universe` split, Devuan/non-systemd behavior, AppArmor packaging
and build flags) are maintained in
[`debian/README.source`](../../debian/README.source) and must stay aligned
with `debian/control` and `debian/rules`.

Compatibility guidance from current distribution metadata (static research;
historical runs on `79cf34a95` are recorded above, and a fresh target
environment/manual CI run is required before claiming validation of current
metadata corrections):

- Debian 13 Trixie stable provides debhelper 13.24.2, default GCC 14.2,
  Boost 1.83 and CMake 3.31.6. This satisfies the declared build floors. The
  Debian package revision is `4.2.0-1`; local artifact names use that
  revision while the upstream product version under review is 4.2.0.
- Debian 12 Bookworm oldstable provides debhelper 13.11.4 and default GCC 12;
  default GCC 12 does **not** meet the C++23 GCC 13 floor. A Bookworm build
  requires an explicit newer toolchain/backport and remains unverified;
  do not lower the language level to make it build.
- Debian testing/unstable currently provide debhelper 14.5. The package
  keeps `debhelper-compat (= 13)`; compatibility level 14 adds
  `dh_installsysusers` to the default sequence, while this package
  overrides it to install the static sysusers policy directly. Do not bump
  debhelper compat without rechecking the generated maintainer scripts and
  service integration on both 13 and 14.
- `libboost-json-dev`, `libboost-url-dev` and the other dependency package
  names must be resolved from the target suite; do not assume availability
  in a non-default component. Check with `apt-cache policy` inside a clean
  target container or VM.

## Package split

| Package | Payload |
|---|---|
| `i2pd` | `/usr/bin/i2pd`, `i2pdctl` and the fifteen native tools; `/etc/i2pd` configuration, tunnel samples and `subscriptions.txt`; `/usr/share/i2pd/certificates` with the compatibility link `/var/lib/i2pd/certificates`; the `i2pd.service` systemd unit; the SysV init script and `/etc/default/i2pd`; sysusers, tmpfiles, logrotate and AppArmor integration; `/usr/share/doc/i2pd` (LICENSE, NOTICE, LICENSE.i2pd-tools, filtered docs/branding and changelog); `i2pd(1)`, `i2pdctl(1)` and all native-tool man pages. |
| `i2pd-tui` | `/usr/bin/i2pd-tui`, its `i2pd-tui(1)` man page, `openi2pd.desktop`, the hicolor SVG/PNG icons and the `/etc/apparmor.d/usr.bin.i2pd-tui` profile. It contains no service definition, init script or `/etc/i2pd` configuration. |
| `-dbgsym` | Debug symbols split by `dh_strip`/`dh_dwz`; Ubuntu emits `.ddeb`, Debian emits `-dbgsym_*.deb`. The manual packaging workflow retains both spellings. |

The daemon package currently also contains the tools on Debian; whether to
split a separate `i2pd-tools` binary package remains an open decision
(`PKG-027`). Fedora already uses a separate `i2pd-tools` subpackage.

## CMake/Ninja build and debhelper rules

[`debian/rules`](../../debian/rules) delegates every build phase to
[`debian/build-driver.sh`](../../debian/build-driver.sh), which uses one
argument-list-safe CMake invocation and downloads nothing. The driver:

- reads `dpkg-buildflags --get CFLAGS`, `CPPFLAGS`, `CXXFLAGS` and `LDFLAGS`
  and passes each as one CMake flag definition; `debian/rules` exports
  `DEB_BUILD_MAINT_OPTIONS = hardening=+all
  reproducible=+timeless,+fixfilepath,+fixdebugpath`, preserves a caller
  `SOURCE_DATE_EPOCH` or derives it from `dpkg-parsechangelog -S Timestamp`,
  and appends `-Wall -pedantic`;
- configures one out-of-tree `build-debian/` directory with
  `-G Ninja`, `-DCMAKE_BUILD_TYPE=RelWithDebInfo`,
  `-DCMAKE_INSTALL_PREFIX=/usr`, `-DCMAKE_INSTALL_SYSCONFDIR=/etc`,
  `-DCMAKE_INSTALL_LOCALSTATEDIR=/var`,
  `-DCMAKE_INSTALL_RUNSTATEDIR=/run`, `-DI2PD_BUILD_TUI=ON`,
  `-DI2PD_BUILD_TOOLS=ON`, `-DWITH_LIBRARY=OFF`, `-DBUILD_TESTING=OFF`,
  `-DI2PD_INSTALL_DOCS=ON`, `-DI2PD_INSTALL_CONFIG=ON`,
  `-DI2PD_OPENSSL_EXPECT=OpenSSL` and `-DI2PD_SERVICE_MANAGER=none`;
- passes `DEB_BUILD_OPTIONS=parallel=N` through as `--parallel N`,
  rejecting duplicate or invalid counts; empty `parallel=` lets Ninja use
  its default; `noopt` keeps hardening flags and appends `-O0` with a Debug
  build type, and `nodoc` is accepted as a no-op because the packaged
  documentation is static source text required by the manifests;
- installs into `debian/tmp` with `DESTDIR` and uses `RelWithDebInfo` so
  `dh_strip`/`dh_dwz` can split debug symbols into the `-dbgsym` package;
- skips CTest in `override_dh_auto_test`; unit tests belong to CI, and
  network-dependent tests are not run during a package build.

`I2PD_SERVICE_MANAGER=none` is deliberate: CMake installs no service
payload, while debhelper owns the service integration. `debian/i2pd.service`
and `debian/i2pd.init` are symlinks to the canonical `contrib/i2pd.service`
and `contrib/sysvinit/i2pd`; `debian/i2pd.sysusers` points to the canonical
sysusers policy, and `debian/i2pd.tmpfiles` contains the same three `0700`
entries as `contrib/tmpfiles.d/i2pd.conf`. Edit the canonical files, not the
symlinks.

`debian/rules` uses:

- `override_dh_install` after `dh_install`: conditional
  `dh_apparmor --profile-name=usr.bin.i2pd -pi2pd` plus
  `dh_apparmor --profile-name=usr.bin.i2pd-tui -pi2pd-tui` when the helper
  is available. Both profiles are shipped by their package manifests and
  the helper calls are package-scoped so each package reloads only its own
  profile;
- `override_dh_installsysusers`: direct installation of
  `debian/i2pd.sysusers` as `/usr/lib/sysusers.d/i2pd.conf` instead of
  invoking the helper (which has no `--no-scripts` option);
- `override_dh_installinit: dh_installinit` for the single SysV
  enable/start/stop action through `invoke-rc.d`, with compat-13 native
  systemd-unit handling delegated to `dh_installsystemd`;
- `override_dh_installsystemd`: conditional standard
  `dh_installsystemd` (or direct unit installation when the helper is
  unavailable) so systemd hosts receive the generated start/restart/stop
  snippets;
- `override_dh_installtmpfiles`: direct installation of
  `debian/i2pd.tmpfiles` as `/usr/lib/tmpfiles.d/i2pd.conf` instead of
  `dh_installtmpfiles`, whose postinst snippet would run
  `systemd-tmpfiles --create` on package operations and reset directory
  modes;
- `override_dh_dwz: dh_dwz --no-dwz-multifile` so multi-file DWZ does not
  emit GNU alternate DWARF forms that the later `debugedit` rejects;
- `override_dh_missing: dh_missing --fail-missing` so any unclaimed CMake
  payload fails the build.

`debian/i2pd.install` explicitly claims files from `debian/tmp`; it never
lists source-tree `docs/` or `assets/branding/` because `dh_install`
prefers the source tree over `debian/tmp` and would bypass CMake filtering.
Expected payload names include the installed `changelog` (compressed to
`changelog.gz` by `dh_compress`), `LICENSE`, `NOTICE`, `README.md`,
`LICENSE.i2pd-tools`, filtered `docs/`/`assets/`, and man pages owned by
the Runtime/Tui/Tools components independently of `I2PD_INSTALL_DOCS`.

## Install, upgrade, remove and purge

Build local binary packages from the repository with:

```sh
sudo apt-get install build-essential debhelper dh-apparmor cmake ninja-build \
  fakeroot lintian autopkgtest systemd shellcheck apparmor apparmor-utils \
  desktop-file-utils libboost-program-options-dev libboost-json-dev \
  libboost-url-dev libssl-dev zlib1g-dev libminiupnpc-dev libncurses-dev \
  perl openssl
dpkg-buildpackage -us -uc -b
```

The packaging build runs unprivileged (`Rules-Requires-Root: no`) and
writes only below `build-debian/` and `debian/tmp/`. A normal install uses
the local `.deb` files, not a repository:

```sh
sudo apt install ./i2pd_4.2.0-1_amd64.deb ./i2pd-tui_4.2.0-1_amd64.deb
dpkg -L i2pd
dpkg -L i2pd-tui
```

**Configuration (`conffiles`).** `/etc/i2pd/i2pd.conf`,
`/etc/i2pd/subscriptions.txt`, `/etc/i2pd/tunnels.conf`,
`/etc/i2pd/tunnels.conf.d/README` and `/etc/default/i2pd` are registered as
`conffiles`. Local edits survive upgrades; dpkg prompts or writes `.dpkg-new`
/ `.dpkg-dist` files when defaults change. No `/var` path is a conffile.
Configuration stays in `/etc/i2pd`; the old `/var/lib/i2pd` configuration
symlinks are not recreated. Only `/var/lib/i2pd/certificates` remains as a
compatibility symlink to `/usr/share/i2pd/certificates`.

**Maintainer script phases.** `debian/preinst` runs only for `install` and
`upgrade`: if `/var/lib/i2pd/certificates` is a real directory (not a
symlink), it moves it to `certificates.dpkg-old`, choosing a unique
timestamped backup if that name or a dangling symlink already exists
(`mv -T` on GNU systems prevents nesting into an existing directory) before
unpack installs the symlink. An aborted upgrade leaves the moved directory
and the administrator can move it back. `debian/postinst` runs on
`configure`/`reconfigure`; it creates the `i2pd` group/user with
`addgroup`/`adduser` if missing, creates missing `/var/lib/i2pd`,
`/var/log/i2pd` and `/run/i2pd` with `0700` ownership `i2pd:i2pd`, and
creates a missing `0600` log file. It repairs only a root-owned otherwise
empty directory (ignoring the packaged certificate link and retained
`certificates.dpkg-old*` backups) or root-owned log file, honors an
administrator `dpkg-statoverride` for the path, never resets an existing
administrator mode/ownership, never starts or stops the service itself, and
does not delete state. `debian/postrm` removes only package-owned files under
`/etc/i2pd` and removes empty directories with `rmdir`, so administrator-added
files survive purge; it removes `/var/lib/i2pd`, `/var/log/i2pd`,
`/run/i2pd` and `/etc/default/i2pd` only on `purge`. Ordinary `remove` and
upgrades keep state and conffiles. The package excludes `debian/` from the
upstream orig tarball through `debian/copyright` `Files-Excluded` and
`debian/watch` notes (no `+ds` repacksuffix is set while the version stays
`4.1.0`). The generated `#DEBHELPER#` snippets own service
enable/disable/start/stop through `invoke-rc.d`; there is no duplicate
manual `update-rc.d` call in the regular package postrm.

**Accounts and directories.** `debian/rules` installs the static
`/usr/lib/sysusers.d/i2pd.conf` and `/usr/lib/tmpfiles.d/i2pd.conf` policies
directly under `/usr/lib/...` (it does not invoke `dh_installsysusers` or
`dh_installtmpfiles`), while the postinst idempotently creates the same
account and directories for non-systemd hosts (Devuan and SysV-only
systems). The systemd unit also declares `StateDirectory=i2pd`,
`RuntimeDirectory=i2pd` and `LogsDirectory=i2pd` with mode `0700`, so
startup does not depend on tmpfiles ordering.

**Service files.** The systemd unit is installed as
`/usr/lib/systemd/system/i2pd.service` (or the vendor lib path) and runs
`/usr/bin/i2pd` in the foreground with `Type=exec`, `User=i2pd`,
`Group=i2pd`, `ProtectSystem=strict`, `NoNewPrivileges=yes`,
`KillMode=mixed`, `KillSignal=SIGINT` and `TimeoutStopSec=660`. It logs to
the journal with `SyslogIdentifier=open-i2pd` and passes `--log=stdout`;
enabling `log = file` or isolated `privsep.log` requires an `ExecStart`
drop-in removing `--log=stdout`. The LSB SysV script is installed as
`/etc/init.d/i2pd` and reads `/etc/default/i2pd`; it runs the same
foreground daemon as user `i2pd` and supports file, syslog or stdout
logging. Use one service manager only; install does not start the router
automatically in the manual packaging job's expectations (the generated
debhelper action follows local policy and `invoke-rc.d` rules). Never
enable a hand-written unit and the package unit simultaneously.

**Certificates migration.** The compatibility link is created at unpack;
`preinst` protects an existing real directory. After upgrade, restore any
locally added trust anchors from `certificates.dpkg-old` into a custom
directory and point `certsdir` at it, or keep the old directory and adjust
the service arguments. Do not write into `/usr/share/i2pd/certificates`,
which is package-owned and read-only. See [`debian/NEWS`](../../debian/NEWS)
and [Upgrade and recovery](../user-guide/install.md#upgrade-and-recovery).

## AppArmor integration

`dh_apparmor` loads the router profile with `i2pd` and the TUI profile
with `i2pd-tui` during package configuration when the helper is available,
creating `/etc/apparmor.d/local/usr.bin.i2pd` and
`/etc/apparmor.d/local/usr.bin.i2pd-tui`. `apparmor` is only `Suggests`, not
a hard dependency; a host without AppArmor (or without the helper during a
build) still ships both profile files without enforcement. The TUI profile
is shipped by the `i2pd-tui` package from
[`contrib/apparmor/usr.bin.i2pd-tui`](../../contrib/apparmor/usr.bin.i2pd-tui)
and has its own narrow terminal/socket/owner-home rules. See
[AppArmor profiles](APPARMOR.md) and
[`contrib/apparmor/README.md`](../../contrib/apparmor/README.md) for the
path model, worker re-exec limitation, local includes and enforcing-mode
limits. Enforcing validation remains pending.

## Debian temporary-file policy limitation (`PKG-029`)

`debian/postinst` preserves an administrator's existing directory ownership
and mode during package upgrades, and `debian/rules` installs
`debian/i2pd.tmpfiles` directly instead of invoking `dh_installtmpfiles`, so
a package upgrade no longer runs a generated `systemd-tmpfiles --create`
step. The tmpfiles policy itself still contains `d` entries that re-apply
`0700 i2pd:i2pd` to `/var/lib/i2pd`, `/var/log/i2pd` and `/run/i2pd`
whenever `systemd-tmpfiles` runs at boot. Package operations therefore keep
administrator modes, but a deliberately widened mode still needs a local
tmpfiles.d drop-in for boot persistence. This limitation is tracked as
`PKG-029` and remains open until directory mode is explicitly chosen as
either immutable policy or operator-mutable and tested; do not claim that
widened modes survive boot on systemd hosts.

## Validation: lintian, autopkgtest and manual CI

[`debian/tests/control`](../../debian/tests/control) defines the bounded
DEP-8 test `smoke` with `Depends: @, i2pd-tui, perl, openssl,
apparmor-utils, desktop-file-utils, systemd | sysvinit-core` and
`Restrictions: allow-stderr`. `debian/tests/smoke`
checks the package split, conffiles, service/init/tmpfiles/sysusers wiring,
`i2pd` account and directories, installed binaries/man pages/docs,
`perl -c i2pdctl`, and optional `systemd-analyze verify`,
`apparmor_parser -Q -T` (both profiles) and `desktop-file-validate`; it never
starts the router, contacts the network or modifies state. The
`systemd | sysvinit-core` alternative keeps the control resolvable on
Devuan and other non-systemd systems; see [Devuan packages](DEVUAN.md).

[`debian/i2pd.lintian-overrides`](../../debian/i2pd.lintian-overrides) and
[`debian/i2pd-tui.lintian-overrides`](../../debian/i2pd-tui.lintian-overrides)
contain package-scoped `possible-gpl-code-linked-with-openssl` overrides for
the historical GPL-2+ Debian changelog/background, not for the router code.
Two deliberate Lintian diagnostics are classified as accepted without adding
overrides:
`custom-compression-in-debian-rules` is expected because
`debian/rules` forces `dh_builddeb -- -Zxz` so older Ubuntu 26.10 Lintian
does not report the newer zstd member default as `malformed-deb-archive`;
`newer-standards-version` is expected on archive Lintian versions whose
newest known policy version precedes `Standards-Version: 4.7.4`. Lintian
still runs with `--fail-on error`, and these warnings remain visible in the
log rather than being hidden by a suppression file.
[`debian/watch`](../../debian/watch) watches GitHub `vX.Y.Z` tags. The
manual `packaging.yml` Debian job runs `dpkg-buildpackage -us -uc -b`,
checks the DWARF transcript, runs `lintian --profile debian --fail-on error`,
installs both packages, runs `systemd-analyze verify` and the smoke test,
validates manifests/split/AppArmor/desktop files, preserves a local conffile
across `dpkg --force-confold -i` reinstall, runs
`autopkgtest --timeout=600`, and checks remove preservation with a realistic
`/var/lib/i2pd/netDb` marker followed by purge cleanup. It also collects
the installed `-dbgsym` archives separately as `.ddeb`/`.deb` evidence.

A separate manual `debian-derivatives.yml` workflow is prepared to build the
source/binary package in Debian stable/testing/unstable, Devuan
stable/testing/unstable and Ubuntu 24.04/26.04/26.10 containers from a
deterministic archive, run lintian/install/reinstall/remove/purge checks,
parse both AppArmor profiles without loading them, and (optionally) build a
bumped revision for Debian or Ubuntu upgrade lifecycle or run host
`piuparts`. The workflow also enables the Ubuntu `universe` component before
builds, removes the official Ubuntu image's dpkg documentation/man
path-exclude list in the disposable container, installs `systemd` for unit
verification where available without starting services, and runs the smoke
test after reinstall/upgrade. `debian/rules` keeps xz `.deb` members so
Ubuntu 26.10 lintian does not reject the newer dpkg-deb zstd default. The
derivative helper replaces any image-provided `/usr/sbin/policy-rc.d` with
an executable script returning 101 and asserts that status before package
operations, so `invoke-rc.d` cannot fall back to implicit service actions.
The upgrade fixture bumps both the top changelog entry and a matching
`debian/NEWS` version, avoiding a Lintian unknown-version warning. It never
starts the router service or publishes packages. Historical manual run
`51612707008` on `79cf34a95` passed the Debian/Devuan/Ubuntu derivative
containers and Debian stable upgrade lifecycle on the earlier metadata
revision; `debian-derivatives.yml` ran Debian stable/testing/unstable, Devuan
stable/testing/unstable and Ubuntu 24.04/26.04/26.10
build/install/reinstall/smoke/remove/purge checks. The current metadata and
fixture corrections require a fresh manual dispatch and remain **Pending CI
compilation** and **Pending CI tests**. The opt-in Ubuntu upgrade lifecycle
and Debian piuparts jobs were skipped, and no service start or AppArmor
enforcing test ran.

## Known limitations and open items

- `PKG-027`: the duplicate `update-rc.d` purge call in the static package
  was resolved by delegation to `dh_installinit`; the open decisions remain
  the Debian `i2pd-tools` split, AppArmor enforcement validation and the
  OpenBSD port build lane.
- `PKG-029`: tmpfiles mode re-application versus upgrade mode preservation
  remains open as described above.
- Debian 12 Bookworm's default GCC 12 does not satisfy the C++23 floor; a
  supported backport/newer compiler path is not validated.
- No hosted Debian repository, apt source, PPA or package archive is
  published. Use local `.deb` files and verify their checksums and
  provenance.
- Both AppArmor profiles are installed and conditionally loaded when the
  helper exists, but enforcing-kernel validation remains pending. Static
  Debian/RPM bundles may omit AppArmor/SELinux policy; adding policy to
  static packages is a pending decision, not security parity.
- Devuan-specific dependency adjustments are covered by the
  `systemd | sysvinit-core` test alternative and guarded helper calls;
  historical Devuan container install/autopkgtest/smoke/remove-purge
  evidence passed in run `51612707008` on `79cf34a95`, while current
  metadata/fixture corrections await fresh CI and booted SysV service start
  remains pending.

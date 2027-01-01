<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/GENTOO.

Documents the local Gentoo/Portage overlay template, its one-service
selection, preserved identifiers and pending validation.
-->

# Gentoo Linux overlay template

The Gentoo/Portage overlay template lives under
[`contrib/gentoo/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/gentoo). It is a local overlay
template for OpenI2Pd 4.3.1, not a published Gentoo repository, overlay
or binary package. No `emerge`, `pkgcheck`, Manifest generation or
package installation has run on this revision.

**Source review only.** Build and runtime tests are pending. See the
[verification procedure](#local-verification-procedure) before generating
the Manifest.

## Overlay layout

- [`metadata/layout.conf`](https://github.com/daviduhden/openi2pd/blob/main/contrib/gentoo/metadata/layout.conf)
  declares `masters = gentoo` and `thin-manifests = true`.
- [`profiles/repo_name`](https://github.com/daviduhden/openi2pd/blob/main/contrib/gentoo/profiles/repo_name) names
  the overlay `openi2pd`.
- [`net-vpn/openi2pd/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/gentoo/net-vpn/openi2pd) contains
  the category `net-vpn` package `openi2pd`; the checked-in ebuild is
  [`openi2pd-4.3.1.ebuild`](https://github.com/daviduhden/openi2pd/blob/main/contrib/gentoo/net-vpn/openi2pd/openi2pd-4.3.1.ebuild)
  and [`metadata.xml`](https://github.com/daviduhden/openi2pd/blob/main/contrib/gentoo/net-vpn/openi2pd/metadata.xml).
- [`acct-group/i2pd/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/gentoo/acct-group/i2pd) and
  [`acct-user/i2pd/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/gentoo/acct-user/i2pd) provide the
  `i2pd` system group and non-login user with recorded home
  `/var/lib/i2pd`.

There is deliberately no checked-in `Manifest`, `distinfo` or invented
source checksum. The ebuild source URI uses the release template with
`${PV}`:

```text
https://github.com/daviduhden/openi2pd/releases/download/v${PV}/openi2pd-${PV}-source.tar.gz
```

After the 4.3.1 release is published, download the 4.3.1 archive and verify
it against the matching published `SHA256SUMS`. Place the verified archive
in the local `DISTDIR` and
generate the Manifest with Gentoo tooling in the distribution job.
Do not commit a fabricated hash or a Manifest made
from an unverified or locally generated archive.

## Package and service contract

The ebuild uses `EAPI=8`, `inherit cmake`, `dev-build/ninja` and
`CMAKE_MAKEFILES_GENERATOR=Ninja`; it builds with CMake and Ninja and
does not invoke GNU make or Python. `KEYWORDS=""` marks the package as
unstable/unkeyworded for local testing rather than claiming an ebuild
keyword.

The package declares `!net-vpn/i2pd` so Portage blocks installing the
upstream `i2pd` package over the same `/usr/bin/i2pd`, `/etc/i2pd` and
service paths. It depends on `acct-group/i2pd` and `acct-user/i2pd`.
The technical identifiers stay `i2pd`, `i2pd-tui`, `i2pdctl`,
`i2pd.service` (systemd) or `/etc/init.d/i2pd` (OpenRC), the `i2pd`
account/group, `/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd`,
`/var/log/i2pd` and `/usr/share/i2pd`; `/etc/openi2pd` is not
introduced.

`IUSE="systemd"` selects exactly one service definition through the
CMake `Service` component:

- default (USE flag off): `local service_manager="openrc"` passes
  `-DI2PD_SERVICE_MANAGER=openrc`, installing `/etc/init.d/i2pd` and
  `/etc/conf.d/i2pd` from `contrib/openrc/`;
- `USE=systemd`: `use systemd && service_manager="systemd"` passes
  `-DI2PD_SERVICE_MANAGER=systemd`, installing `i2pd.service` and the
  `sysusers.d`/`tmpfiles.d` snippets (`i2pd.conf`) from `contrib/`.

The build also passes `-DI2PD_INSTALL_CONFIG=ON` (the service reads
`/etc/i2pd/i2pd.conf`), `-DWITH_BINARY=ON`, `-DWITH_LIBRARY=OFF`,
`-DI2PD_BUILD_TUI=ON`, `-DI2PD_BUILD_TOOLS=ON`,
`-DI2PD_INSTALL_DOCS=ON` and `-DBUILD_TESTING=OFF`. The TUI is an
interactive client and is never a service. The ebuild does not call
`systemctl enable`, `rc-update add` or any other start/enable action on
installation. CMake installs the standard `Runtime`, `Tui`, `Tools`,
`Documentation` and selected `Service` payloads; CMake documentation is
kept under the preserved `/usr/share/doc/i2pd` path rather than a
Gentoo `PF`-versioned doc directory.

OpenRC creates the `0700` data, runtime and log directories on start
and checks the `i2pd` account through its packaged runscript. The
systemd selection installs the canonical `i2pd.service` with
`KillSignal=SIGINT`, `KillMode=mixed`, `TimeoutStopSec=660` and `0700`
state/runtime/log paths. In both cases the package creates the account
through the `acct-group`/`acct-user` packages and leaves enablement to
the administrator. No AppArmor or SELinux policy is installed by this
template; the generic AppArmor/SELinux recipes remain separate.

## Local verification procedure

Use a disposable Gentoo environment. Import the overlay directory
with your normal Gentoo overlay method, verify the release archive, and
generate a local Manifest on that host:

```sh
# Example only: adjust the overlay path and profile on the Gentoo host.
sudo ln -s /path/to/openi2pd/contrib/gentoo /var/db/repos/openi2pd
cd /var/db/repos/openi2pd/net-vpn/openi2pd
sudo ebuild openi2pd-4.3.1.ebuild manifest
sudo pkgcheck scan
sudo emerge --ask net-vpn/openi2pd
```

The exact overlay registration, profile, `DISTDIR`, `emerge` and
`pkgcheck` commands depend on the Gentoo host and are unvalidated here.
`ebuild ... manifest` must run only after the archive checksum matches
the published release evidence; do not copy a generated Manifest into
this repository.

After an explicit install on a disposable system, verify the selected
service definition and preserved paths:

```sh
/usr/bin/i2pd --version
/usr/bin/i2pd-tui --version
ls -ld /etc/i2pd /var/lib/i2pd /run/i2pd /usr/share/i2pd
rc-service i2pd status  # OpenRC selection
systemctl status i2pd.service  # systemd selection
```

Do not run both service definitions. Enable and start only the selected
manager explicitly after reviewing `/etc/i2pd/i2pd.conf` and tunnel
configuration. Opening the local TUI requires running it as the `i2pd`
account or with matching socket ownership; it is not a daemon
dependency. Preserve `/var/lib/i2pd` and its sensitive runtime state
privately, including keys, `i2pcontrol.passwd` and `sybil-analysis/`
blocklist/report files when those opt-in features are enabled. Uninstall
the package with the selected package manager; remove `/var/lib/i2pd`
only manually after stopping all writers and keeping a private backup.

## Pending evidence

Still pending: a real Gentoo/OpenRC and systemd merge with the account
packages, `pkgcheck`/Manifest verification, CMake/Ninja build, installed
payload inspection, service enable/start/stop/restart behavior, the
660-second stop budget, upgrade/uninstall data preservation, and a
clean overlay publication review. No current-worktree Gentoo package or
service result is claimed.

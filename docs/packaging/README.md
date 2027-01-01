<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/README.

Indexes the maintained distribution packaging, its source maps,
checkers, status vocabulary and preserved system identifiers.
-->

# Packaging overview

Choose a [platform installation guide](../user-guide/install.md) for a
first installation. For a distribution build, start with the recipe table
below. The [compatibility matrix](COMPATIBILITY.md) lists the evidence for
each build, installation, service and upgrade, including untested paths.

## Choosing a source

The 4.3.1 preparation targets Debian, Devuan, Ubuntu, Fedora/RPM, OpenBSD
and the local Gentoo, Guix and Nix templates at 4.3.1. The checked-in
Arch/Artix recipes, Linux Homebrew formula and RPM `source.sha256` manifest
remain pinned to the verified published 4.3.0 source archive until the
post-publication metadata workflow updates them after verified 4.3.1
release publication; do not pre-seed an unverified 4.3.1 digest. Check the
recipe URL and digest before comparing results with a local checkout. The
[4.3.0 release record](../releases/4.3.0.md) remains the latest published
release with binaries and historical evidence; see the
[4.3.1 release record](../releases/4.3.1.md) for pending 4.3.1 preparation
and [4.2.0](../releases/4.2.0.md) for earlier history. A local template does
not establish availability in a distribution repository.

## Documentation in packages

CMake installs the public guides, artwork and legal notices through the
`Documentation` component. Use its staged output when splitting packages.
Copying the source tree bypasses the file filters and may include internal
records. Keep the source archive intact for contributors who need to
reproduce repository checks. The `Runtime`, `Tui`, `Mail`, `Irc` and `Tools` components
install the manual pages for their own binaries even when
`I2PD_INSTALL_DOCS=OFF`.

Optional native Windows client source builds and experimental
portability status are tracked in
[Windows platform](../platforms/windows.md) and
[component compatibility](../platforms/compatibility.md); the Windows
release helper does not yet stage those clients.

## Optional Unix clients

The 4.3.1 preparation and the published 4.3.0 release can build
[terminal mail](../user-guide/mail/terminal.md)
and [IRC](../user-guide/irc/README.md) independently through opt-in build
profiles. Each requires wide ncurses. The default packages and the earlier
4.2.0 release do not include them; check the selected package or build.

| Selection | Mail | IRC | Optional private messaging for IRC | Optional OpenPGP mail |
|---|---|---|---|---|
| CMake | `I2PD_BUILD_MAIL=ON`, component `Mail` | `I2PD_BUILD_IRC=ON`, component `Irc` | `I2PD_WITH_OTR=ON` | `I2PD_WITH_OPENPGP=ON` with Mail |
| [Debian, Devuan, Ubuntu](DEBIAN.md#optional-build-profiles) | `pkg.i2pd.mail` | `pkg.i2pd.irc` | Add `pkg.i2pd.otr` | Add `pkg.i2pd.openpgp` |
| [RPM](FEDORA.md#optional-client-builds) | `--with mail` | `--with irc` | Add `--with otr` | Add `--with openpgp` |
| [Nix](NIX.md) | `withMail = true;` | `withIrc = true;` | Add `withOtr = true;` | Add `withOpenpgp = true;` |
| [Guix](GUIX.md) | `#:mail? #t` | `#:irc? #t` | Add `#:otr? #t` | Add `#:openpgp? #t` |

These settings default to off. Package builds that select clients use
`I2PD_APPLICATIONS_REQUIRED=ON` so a missing executable or requested
provider fails configuration. OTR needs dynamic linking and system
`libotr` 4.1.1 or later in the 4.x series plus `libgcrypt`. Only IRC
uses the provider. Keep these interactive programs out of daemon units
and worker roles. See [running as a login user](../service-management.md#interactive-applications).

For [OpenPGP mail](../user-guide/mail/openpgp.md) enable
`I2PD_WITH_OPENPGP=ON` with Mail. The provider requires dynamic linking,
a supported Linux x86_64/arm64 (or OpenBSD/Windows) platform and a
maintained GPGME 2.3.1+ or a distributor-verified 1.18+ 1.x package with
explicit `I2PD_GPGME_BACKPORT=ON`. Public import also requires GPGME 1.24+
and a GnuPG 2.4.6+ engine; keep GPGME and GnuPG security updates current.
Debian's `pkg.i2pd.mail` and `pkg.i2pd.openpgp` profiles together select
`i2pd-mail-openpgp` on amd64 or arm64. The RPM `--with mail --with openpgp`
selection builds `i2pd-mail-openpgp` or `i2pd-git-mail-openpgp` instead of
the plain `-mail` package. Nix uses `withOpenpgp = true;` with `withMail`
and Guix uses `#:openpgp? #t` with `#:mail?`. Each plain and protected
variant installs the same executable and conflicts with the other
variant. Verify the GPGME security revision, the engine package and the
generated runtime dependencies against the
[Debian](DEBIAN.md#optional-build-profiles),
[Fedora](FEDORA.md#optional-client-builds),
[Nix](NIX.md#package-expression) and
[Guix](GUIX.md#package-template) requirements. The RPM, Nix and Guix
OpenPGP variants are statically maintained only; see the per-distribution
notes for the Fedora 44 GPGME floor and the Guix `gpgme-2` package
selection.

For IRC, RPM, Nix and Guix check the [CMake compilation database](https://cmake.org/cmake/help/latest/variable/CMAKE_EXPORT_COMPILE_COMMANDS.html)
for the `I2PD_HAVE_OTR=1` definition. It must match the requested
provider even when an older source silently ignores a CMake switch.
This checks the compiler options. Review the installed dependencies
and test a private conversation separately.

Before distributing a build, check the selected executables and section 1
manuals in the package file lists. Check that the router and mail package
dependencies exclude `libotr`. Verify the default build and each client
alone, both together, IRC with the provider and a rejected provider
request without IRC. Keep personal profiles and messages out of package
archives, installation tests and reports.

## Preserved identifiers and paths

Packaging preserves the established technical identities so existing
installations remain upgrade-compatible. The product name `OpenI2Pd` remains
visible in documentation, desktop integration and branding assets. Desktop
and installer artwork derives from the canonical symbol in `assets/branding/`
and follows the [brand guidelines](../design/BRAND-GUIDELINES.md),
[iconography](../design/ICONOGRAPHY.md) and
[asset inventory](../branding/assets.md); packages must not introduce
independent brand colors or replace the supplied reference artwork.
The Unix paths below are the packaged Linux defaults unless a row
names another platform. Check the installed service arguments before
moving state or changing account permissions.

| Kind | Preserved identifier |
|---|---|
| Binaries | `i2pd`, `i2pd-tui`, the native tools and, where packaged, `i2pdctl`. The Windows installer and ZIP omit `i2pdctl`. |
| Packages | `i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd-selinux`, `i2pd-doc` (RPM); `openi2pd` names with distribution conflicts/provides on Arch/Artix; see individual pages |
| Service | `i2pd.service` and manager-specific `i2pd` service names |
| Account | Linux system services generally use `i2pd:i2pd`. The OpenBSD port uses `_i2pd`. Linux Homebrew runs under the login user. Windows uses the desktop user or a separately configured service account. |
| Configuration | `/etc/i2pd` (`i2pd.conf`, `tunnels.conf`, `tunnels.conf.d`, `subscriptions.txt`) |
| State | `/var/lib/i2pd` (Linux), `/var/i2pd` (OpenBSD) |
| Runtime | `/run/i2pd` |
| Logs | `/var/log/i2pd` |
| Certificates and shared data | `/usr/share/i2pd` |
| Journal filter | `SyslogIdentifier=open-i2pd` |
| Homebrew mutable paths | `$(brew --prefix)/etc/i2pd`, `$(brew --prefix)/var/lib/i2pd`, `$(brew --prefix)/var/log/i2pd`, `$(brew --prefix)/var/run/i2pd`; canonical `share/i2pd/certificates` |
| Windows mutable paths | `%APPDATA%\i2pd` (configuration samples, trust anchors, tunnels, runtime keys/netDb/torrent state); no package-owned `/var` or system-wide path |
| Sensitive runtime state | Under the data directory (`/var/lib/i2pd`, `/var/i2pd`, Homebrew `var/lib/i2pd`, Windows `%APPDATA%\i2pd`): keys, netDb, torrent state, `i2pcontrol.passwd` hashed credential artifact and opt-in `sybil-analysis/` blocklist/reports |

The alternative `/etc/openi2pd`, `/var/lib/openi2pd` and `/var/log/openi2pd`
paths are intentionally **not** introduced. Renaming persisted paths, unit
names or account identities requires a separate migration design with an
upgrade and rollback test; a packaging change must not perform that rename
implicitly. Distribution packages named `i2pd` from other projects are not
automatically an update path for OpenI2Pd; review local conflicts before
installing. Gentoo, Nix/NixOS and GNU Guix templates preserve the same
`i2pd` paths and account/service identities; their service definitions never
enable or start the router on installation. `i2pcontrol.passwd` is a hashed
native credential artifact (not Java bcrypt) and
`sybil-analysis/blocklist-sybil.txt` plus
`sybil-analysis/results/sybil-<epoch>.txt.gz` are opt-in persisted Sybil
artifacts; back them up privately with the rest of the data directory and
never include them in logs, reports or package payloads.

## Package and documentation matrix

| Platform or task | Guide | Scope |
|---|---|---|
| Debian family | [Debian](DEBIAN.md), [Devuan](DEVUAN.md), [Ubuntu](UBUNTU.md) | Common Debian source package with distribution-specific service and upgrade checks |
| Fedora | [RPM](FEDORA.md), [Atomic and bootc](FEDORA-ATOMIC.md) | RPMs and source RPMs. Image deployment and rollback require separate testing. |
| Arch and Artix | [Arch](ARCH.md), [Artix](ARTIX.md), [Pacman](PACMAN.md) | Stable and Git variants with separate Artix init packages |
| Homebrew | [Linux formula](HOMEBREW.md) | Source installation on Linux x86_64 and arm64 |
| Local templates | [Gentoo](GENTOO.md), [Nix and NixOS](NIX.md), [GNU Guix](GUIX.md) | Local packaging and service definitions pending platform testing |
| OpenBSD | [Validation](../security/openbsd-validation.md), [installation](../user-guide/install.md) | Port template and rc.d integration |
| Windows | [ZIP and installer](WINDOWS.md) | Staging tools, runtime libraries, offline help and upgrade checklist |
| Experimental source ports | [FreeBSD](FREEBSD.md), [NetBSD](NETBSD.md), [macOS](MACOS.md) | Build restrictions and service templates for development. No release packages. |
| Static musl and containers | [Reproducibility](REPRODUCIBILITY.md) | Build inputs and evidence for comparing packages |
| System integration | [Init systems](INIT-SYSTEMS.md), [AppArmor](APPARMOR.md), [SELinux](SELINUX.md) | Service selection and confinement limits |

## Source map

- `debian/` is the common Debian source package used by Debian, Devuan and
  Ubuntu. It contains `control`, `rules`, `build-driver.sh`, `changelog`,
  `copyright`, install manifests, `i2pd.preinst`, `postinst`, `postrm`, service
  and init symlinks, sysusers/tmpfiles files, lintian overrides, watch and
  `tests/`. It builds with `-DI2PD_SERVICE_MANAGER=none`; debhelper owns the
  service integration.
- `contrib/static/` contains the prebuilt static musl build/package scripts,
  a separate `contrib/static/debian/` source tree (native `3.0 (native)`
  format, separate maintainer scripts; its control recommends
  `ca-certificates` and `logrotate`) and `contrib/static/i2pd.spec` (which
  requires `logrotate` and recommends `ca-certificates`).
- `contrib/rpm/` contains the Fedora stable and rolling specs, release
  checksum and maintainer notes.
- `contrib/selinux/` contains the `openi2pd` targeted policy module and its
  interface/file contexts.
- `contrib/apparmor/` contains the router and TUI AppArmor profiles and the
  container sample profile.
- `contrib/arch/` contains Arch Linux `PKGBUILD`/`.SRCINFO` recipes; this
  directory is intended for the stable `openi2pd` and rolling
  `openi2pd-git` packages.
- `contrib/artix/` contains the Artix packages with OpenRC, runit, s6 and
  dinit init variants. Choose one matching prefix for all files from the
  published [4.3.0 release downloads](https://github.com/daviduhden/openi2pd/releases/tag/v4.3.0);
  4.3.1 artifacts follow after release publication and metadata update.
- `contrib/homebrew/` contains the Linux-only Homebrew formula and its
  maintainer notes.
- `contrib/gentoo/` contains the local Gentoo/Portage overlay template
  (`metadata/layout.conf`, `profiles/repo_name`, `net-vpn/openi2pd/` and
  `acct-group/i2pd`/`acct-user/i2pd` ebuilds); it has no Manifest or
  checksum and is not published.
- `contrib/nix/` contains the local-source `openi2pd.nix` package
  expression, `nixos-module.nix` (`services.openi2pd`, unit
  `i2pd.service`) and README; no fetcher hash or lockfile is checked in.
- `contrib/guix/` contains `openi2pd.scm` (`cmake-build-system`, Ninja),
  `openi2pd-service.scm` (`shepherd-root-service-type`) and README; no
  invented base32 hash or lockfile is checked in.
- `build/win_installer.iss`, `build/build_mingw.cmd`,
  `build/windows-runtime.sh` and `build/windows-manual/` implement the
  Windows installer/ZIP/CHM/runtime-licence contract documented in
  [Windows packaging](WINDOWS.md). The [experimental Unix ports](../development/README.md#experimental-unix-ports)
  have no distribution package.
- `contrib/{systemd,openrc,runit,s6,s6-rc,dinit,sysvinit,shepherd,upstart}/`,
  `contrib/i2pd.service`, `contrib/systemd/`, `contrib/openrc/README.md`,
  `contrib/runit/README.md`, `contrib/s6/README.md`,
  `contrib/s6-rc/README.md`, `contrib/shepherd/README.md`,
  `contrib/sysvinit/README.md`, `contrib/sysusers.d/i2pd.conf` and
  `contrib/tmpfiles.d/i2pd.conf` supply native service, account and
  directory definitions.
- `contrib/openbsd/` provides the native OpenBSD rc.d/login-class files and
  the external port template under `contrib/openbsd/port/`.
- `contrib/docker/` contains the multi-stage container image.
- `contrib/ci/` contains maintenance helpers used by the manual Debian,
  Arch/Artix, Fedora, Homebrew, AppArmor and reproducibility workflows.
- `tools/scripts/update-packaging-metadata.pl` synchronizes version, source
  checksum, RPM, Homebrew, OpenBSD, Arch/Artix `PKGBUILD` including versioned
  `.SRCINFO` `depends`/`provides`, man-page and `i2pdctl` metadata. It
  validates before atomic writes and never commits, tags or publishes.
- `scripts/packaging/check-packaging-inventory.pl` performs read-only
  structural checks of Debian, RPM, Homebrew, OpenBSD, Arch/Artix,
  AppArmor, Gentoo, Nix/NixOS, GNU Guix, Windows and experimental port
  documentation. `packaging.yml` runs it against the real
  tree and `validation.yml` runs its `packaging-inventory.t` mutation
  suite. It also rejects Python, GNU make, hidden downloads, fabricated
  hashes, Manifests, distinfo and lockfiles in the new templates.
- Container jobs return ownership of evidence directories to the runner
  before finalization. The port jobs invoke `contrib/ci/unix-port-test.sh`
  through `sh` as an unprivileged user in a separate build directory.

## Checkers and validation workflows

Compile-free contracts that must stay synchronized with these files:

- `tests/check-packaging.cmake` — packaging paths, manifests, maintainer
  script phases, AppArmor rules, OpenBSD PLIST/sample mirrors, RPM/Homebrew,
  Arch/Artix metadata/helper and public documentation filters.
- `tests/check-unix-services.cmake` compares the experimental rc.d and
  launchd definitions with the daemon options. It does not install or
  start a service.
- `scripts/packaging/check-packaging-inventory.pl` and
  `tools/tests/packaging-inventory.t` — structured inventory, RPM/Homebrew/
  Arch/Artix, AppArmor and documentation-link validation with mutation tests;
  run in `packaging.yml` and `validation.yml`.
- `tests/check-services.cmake` — service unit/script semantics, stop budgets,
  account/path conventions, manager matrix and documentation caveats.
- `tests/check-selinux-policy.cmake` — SELinux domains, roles, labels, ports,
  booleans, worker transitions and documentation constraints.
- `tests/check-build-system.cmake`, `tests/check-legal-metadata.cmake` —
  CMake install components, service selection, licenses/NOTICE and
  distribution attribution.
- `tools/scripts/update-packaging-metadata.pl --check` and
  `tools/tests/update-packaging-metadata.t` — package metadata and versioned
  `.SRCINFO` consistency.
- `tools/scripts/check-workflows.pl` — manual-only trigger, permission,
  pinned-action and packaging-workflow contracts.
- `tools/scripts/check-doc-links.pl` and `tools/scripts/check-doc-nav.pl` —
  documentation links, anchors and navigation; both run in `packaging.yml`.

Manual-only GitHub Actions workflows validate what can safely run on hosted
runners: `packaging.yml` (service contracts, component staging, Debian build
and lifecycle, static musl, container), `debian-derivatives.yml`
(Debian/Devuan/Ubuntu including Ubuntu 26.04, universe/autopkgtest and
optional upgrade lanes), `rpm-distribution.yml` (Fedora RPM, Mock, SELinux
compile and optional Cloud/bootc VMs), `arch-artix.yml` (Arch/Artix and git
recipes with pacman lifecycle checks), `apparmor-reproducibility.yml`
(memory-only AppArmor parse and two-build Debian comparison),
`homebrew-formula.yml` (Linux formula style/audit/install/test and optional
evidence bottles) and `packaging-metadata.yml` (metadata check or workspace
patch including new files via intent-to-add). They create evidence artifacts
only and never publish packages, repositories, bottles or images. See
[CI policy](../ci.md) for the current run inventory and historical results.

## Related documentation

- [Compatibility matrix](COMPATIBILITY.md)
- [Gentoo Linux overlay template](GENTOO.md)
- [Nix and NixOS templates](NIX.md)
- [GNU Guix templates](GUIX.md)
- [Windows packaging contract](WINDOWS.md)
- [FreeBSD portability status](FREEBSD.md)
- [NetBSD portability status](NETBSD.md)
- [macOS portability status](MACOS.md)
- [Reproducibility and reproducible builds](REPRODUCIBILITY.md)
- [Init systems](INIT-SYSTEMS.md)
- [Service management](../service-management.md)
- [Installing OpenI2Pd](../user-guide/install.md)
- [Build system and install components](../build-system.md)
- [Dependencies](../dependencies.md)
- [SELinux policy on Fedora](SELINUX.md)
- [SELinux and AppArmor scope note](../security/privilege-separation.md)
- [4.3.1 release record](../releases/4.3.1.md) (pending 4.3.1
  preparation and validation)
- [4.3.0 release record](../releases/4.3.0.md) (latest published release
  with exact evidence)
- [4.2.0 release record](../releases/4.2.0.md) (published,
  validated historical evidence)

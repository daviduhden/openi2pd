<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/README.

Indexes the maintained distribution packaging, its source maps,
checkers, status vocabulary and preserved system identifiers.
-->

# Packaging overview

This section documents the maintained distribution packaging recipes for
openi2pd. The default manual packaging matrix on `79cf34a95` passed on
2026-12-24: Arch/Artix `51612639313` (all ten stable/git rows),
Fedora 44/45/Rawhide RPM/Mock/SELinux compile `51612645099`, Packaging
`51612650351`, Debian derivatives and Debian stable upgrade lifecycle
`51612707008`, Homebrew `51614061005` (x86_64/arm64; formula built from
the published v4.1.0 source archive, not current-tree source), AppArmor parsing and
Debian package-byte reproducibility `51612724948`, and metadata
`51612719187`. Those runs are historical evidence for `79cf34a95`, not
validation of later edits. The Arch/Artix helper in that historical run
logged namcap output without failing on `E:` diagnostics and did not enforce
the exact split package set; the current recipes add `hicolor-icon-theme`,
disable the implicit debug split, map build paths and make the helper fail on
namcap errors, package-set mismatches and embedded build paths. Debian
metadata corrections, the docs TSV install filter and these packaging edits
are **Implemented / static**, **Pending CI compilation** and **Pending CI
tests** until a fresh manual dispatch passes. The new local Gentoo/Portage
overlay template, Nix/NixOS and GNU Guix package/service templates, the
Windows ZIP/installer contract and the blocked FreeBSD/macOS portability
records are likewise **Implemented / static**, **Pending CI compilation**
and **Pending CI tests**; no repository, overlay, channel, bottle, package
or device support is claimed for them. Local VM/runtime service
start, AppArmor/SELinux enforcing, opt-in Cloud/Atomic VM, clean-chroot,
Ubuntu upgrade/piuparts, Homebrew current-tree source builds, Windows
installer/upgrade validation and package or bottle publication remain
**Pending CI** or **Blocked** as recorded per page and in the
[compatibility matrix](COMPATIBILITY.md). The published stable release
remains **4.1.0**; its validated artifacts and
[4.1.0 readiness register](../release/4.1.0-readiness.md) are historical
release evidence. The packaging additions in this tree do not create a new
router release, tag or repository channel.

## Status vocabulary

Packaging documentation uses the project status vocabulary from
[`AGENTS.md`](../../AGENTS.md):

- **Implemented / static**: source files, metadata and documentation exist
  and have been reviewed statically; no package build or runtime result is
  claimed.
- **Pending CI compilation**: the relevant manual workflow has not compiled
  or packaged the current revision.
- **Pending CI tests**: build/install/service/VM tests have not run on the
  current revision.
- **Validated by CI**: a named manual workflow run passed on the exact
  published revision; the run, revision and scope must be recorded.

A recipe existing in the tree is not evidence of distribution support,
package availability or runtime compatibility. The
[compatibility matrix](COMPATIBILITY.md) records per-platform status and
distinguishes the validated 4.1.0 release artifacts from this static
packaging work.

## Preserved identifiers and paths

Packaging preserves the established technical identities so existing
installations remain upgrade-compatible. The product name `openi2pd` remains
visible in documentation, desktop integration and branding assets.

| Kind | Preserved identifier |
|---|---|
| Binaries | `i2pd`, `i2pd-tui`, the native tools and `i2pdctl` |
| Packages | `i2pd`, `i2pd-tui`, `i2pd-tools`, `i2pd-selinux`, `i2pd-doc` (RPM); `openi2pd` names with distribution conflicts/provides on Arch/Artix; see individual pages |
| Service | `i2pd.service` and manager-specific `i2pd` service names |
| Account | `i2pd` user and group |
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
automatically an update path for openi2pd; review local conflicts before
installing. Gentoo, Nix/NixOS and GNU Guix templates preserve the same
`i2pd` paths and account/service identities; their service definitions never
enable or start the router on installation. `i2pcontrol.passwd` is a hashed
native credential artifact (not Java bcrypt) and
`sybil-analysis/blocklist-sybil.txt` plus
`sybil-analysis/results/sybil-<epoch>.txt.gz` are opt-in persisted Sybil
artifacts; back them up privately with the rest of the data directory and
never include them in logs, reports or package payloads.

## Package and documentation matrix

| Distribution or artifact | Source paths | Documentation | Prepared validation |
|---|---|---|---|
| Debian (common `debian/`) | `debian/` | [Debian packages](DEBIAN.md) | `packaging.yml` Debian job and `debian-derivatives.yml` passed build/install/reinstall/smoke/remove-purge/autopkgtest and Debian upgrade lifecycle on `79cf34a95` (historical metadata revision); current control/copyright/changelog/Boost-floor/NEWS/policy-rc.d fixture corrections await fresh CI; service start/enforcing pending |
| Devuan | `debian/` with SysVinit service | [Devuan packages](DEVUAN.md) | Devuan stable/testing/unstable container build/install/autopkgtest/remove-purge passed on `79cf34a95`; current fixture asserts policy-rc.d and awaits fresh CI; booted SysV service start pending; no Devuan repository |
| Ubuntu | `debian/` | [Ubuntu packages](UBUNTU.md) | Ubuntu 24.04/26.04/26.10 containers, universe and `.ddeb` checks passed on `79cf34a95`; current Debian metadata corrections await fresh CI; opt-in upgrade lifecycle pending; no PPA |
| AppArmor | `contrib/apparmor/usr.bin.i2pd`, `contrib/apparmor/usr.bin.i2pd-tui`, `contrib/apparmor/docker-i2pd` | [AppArmor profiles](APPARMOR.md) | `apparmor_parser -Q -T` and static contracts passed on `79cf34a95`; enforcing-kernel test pending |
| Arch Linux | `contrib/arch/openi2pd/`, `contrib/arch/openi2pd-git/` | [Arch Linux packages](ARCH.md) | Historical `79cf34a95` run passed `makepkg`, `.SRCINFO`, pacman install/reinstall/upgrade/remove and static init assets, but its helper logged namcap output without failing on `E:` diagnostics and did not enforce the split package set; current recipes fix hicolor-icon-theme, disable the implicit debug split, map build paths and await fresh strict CI; clean-chroot/VM service start pending; no AUR/repo publication |
| Artix Linux | `contrib/artix/openi2pd/`, `contrib/artix/openi2pd-git/`, `contrib/artix/openi2pd-{openrc,runit,s6,dinit}/` | [Artix Linux packages](ARTIX.md) | Historical `79cf34a95` run passed package/pacman/init-asset checks for all stable/git OpenRC/runit/s6/dinit rows with the same namcap/package-set helper limitations; current recipes and helper await fresh strict CI; booted service start pending; no repository publication |
| Pacman packaging contract | PKGBUILD and `.SRCINFO` files under `contrib/arch/` and `contrib/artix/` | [Pacman package contract](PACMAN.md) | `update-packaging-metadata.pl --check` and package lifecycle checks passed; no publication |
| Fedora 44/45/Rawhide | `contrib/rpm/i2pd.spec`, `contrib/rpm/i2pd-git.spec`, `contrib/rpm/i2pd.rpmlintrc`, `contrib/rpm/source.sha256`, `contrib/ci/fedora-*.sh` | [Fedora RPM packages](FEDORA.md) | Fedora 44/45/Rawhide RPM builds, 211 selected `%check` tests (203 passed + 8 capability skips; no clean-group rerun), rpmlint, Mock and SELinux policy compile passed; opt-in Cloud/Atomic VM install/service/enforcing pending; stable v4.1.0 archive lacks new SELinux files and fails clearly, while pre-release CI uses a deterministic checkout archive |
| Fedora Atomic and bootc | Same RPM set, `contrib/ci/fedora-atomic-vm-test.sh` | [Fedora Atomic and bootc](FEDORA-ATOMIC.md) | Bootc/rpm-ostree VM validation pending; bootc lane requires KVM unless the opt-in `atomic_tcg` input is selected, with pinned bootc digests |
| SELinux policy | `contrib/selinux/openi2pd.te`, `.if`, `.fc`, `README.md` | [SELinux policy](SELINUX.md) | Compile job and static contract; enforcing VM validation pending |
| Homebrew on Linux | `contrib/homebrew/Formula/openi2pd.rb`, `contrib/homebrew/README.md`; external tap | [Homebrew on Linux](HOMEBREW.md) | Style, strict audit, source install, formula test, linkage, services info and path layout passed on x86_64 and arm64 on `79cf34a95` using the formula's published v4.1.0 source archive, not current-tree source; bottles never published; current-tree source and service execution pending |
| Gentoo Linux overlay template | `contrib/gentoo/` (`net-vpn/openi2pd`, `acct-group/i2pd`, `acct-user/i2pd`) | [Gentoo Linux](GENTOO.md) | Implemented / static; Pending CI compilation and Pending CI tests; no Manifest/checksum or repository publication; no ebuild/emerge/service validation |
| Nix and NixOS templates | `contrib/nix/openi2pd.nix`, `contrib/nix/nixos-module.nix` | [Nix and NixOS](NIX.md) | Implemented / static; Pending CI compilation and Pending CI tests; local-source expression, `services.openi2pd` disabled by default; no nixpkgs/flake/cache publication |
| GNU Guix templates | `contrib/guix/openi2pd.scm`, `contrib/guix/openi2pd-service.scm` | [GNU Guix](GUIX.md) | Implemented / static; Pending CI compilation and Pending CI tests; local-file package and Shepherd service type; no channel/substitute publication |
| Windows ZIP and Inno Setup contract | `build/win_installer.iss`, `build/build_mingw.cmd`, `build/windows-runtime.sh`, `build/windows-manual/` | [Windows packaging contract](WINDOWS.md) | Contract and manual helper are Implemented / static; Windows manual/MSYS2/MSVC lanes ran historically on `79cf34a95`; current installer build, install/upgrade/uninstall and `%APPDATA%` validation have no opt-in lane yet and remain Pending CI |
| FreeBSD and macOS portability records | No recipe; CMake platform gate rejects both | [FreeBSD status](FREEBSD.md), [macOS status](MACOS.md) | Blocked portability design; Implemented / static documentation only; no support, recipe, package, bottle or runtime claim |
| Init-system definitions | `contrib/{systemd,openrc,runit,s6,s6-rc,dinit,sysvinit,shepherd,upstart}/`, `contrib/i2pd.service` | [Init systems](INIT-SYSTEMS.md) and [Service management](../service-management.md) | Service contracts and `service-install-matrix` staging passed; no manager start in that job |
| Static musl packages and container | `contrib/static/build-musl.sh`, `contrib/static/package.sh`, `contrib/static/debian/`, `contrib/static/i2pd.spec`, `contrib/docker/` | [Reproducibility](REPRODUCIBILITY.md), [Install guide](../user-guide/install.md) | `packaging.yml` static-musl and container build jobs passed; package execution/runtime and two-build reproducibility pending |
| OpenBSD | `contrib/openbsd/`, `contrib/openbsd/port/` | [OpenBSD validation](../security/openbsd-validation.md), [Install guide](../user-guide/install.md) | Port template and service contracts static; `pkg_create`/`pkg_add` pending |
| Compatibility overview | All of the above | [Compatibility matrix](COMPATIBILITY.md) | Per-platform status vocabulary and evidence gaps |

## Source map

- `debian/` is the common Debian source package used by Debian, Devuan and
  Ubuntu. It contains `control`, `rules`, `build-driver.sh`, `changelog`,
  `copyright`, install manifests, `preinst`, `postinst`, `postrm`, service
  and init symlinks, sysusers/tmpfiles files, lintian overrides, watch and
  `tests/`. It builds with `-DI2PD_SERVICE_MANAGER=none`; debhelper owns the
  service integration.
- `contrib/static/` contains the prebuilt static musl build/package scripts,
  a separate `contrib/static/debian/` source tree (native `3.0 (native)`
  format, separate maintainer scripts) and `contrib/static/i2pd.spec`.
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
  dinit init variants; no Artix package is published.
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
  [Windows packaging](WINDOWS.md); no FreeBSD or macOS recipe exists and
  the CMake platform gate rejects both platforms.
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
  AppArmor, Gentoo, Nix/NixOS, GNU Guix, Windows/FreeBSD/macOS design docs
  and documentation metadata; `packaging.yml` runs it against the real
  tree and `validation.yml` runs its `packaging-inventory.t` mutation
  suite. It also rejects Python, GNU make, hidden downloads, fabricated
  hashes, Manifests, distinfo and lockfiles in the new templates.
- `contrib/ci/` helpers have executable modes and are invoked through `bash`
  where required; their evidence directories are chowned to the runner after
  container execution before finalization.

## Checkers and validation workflows

Compile-free contracts that must stay synchronized with these files:

- `tests/check-packaging.cmake` — packaging paths, manifests, maintainer
  script phases, AppArmor rules, OpenBSD PLIST/sample mirrors, RPM/Homebrew,
  Arch/Artix metadata/helper and documentation-TSV install contracts.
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
- [macOS portability status](MACOS.md)
- [Reproducibility and reproducible builds](REPRODUCIBILITY.md)
- [Init systems](INIT-SYSTEMS.md)
- [Service management](../service-management.md)
- [Installing openi2pd](../user-guide/install.md)
- [Build system and install components](../build-system.md)
- [Dependencies](../dependencies.md)
- [SELinux policy on Fedora](SELINUX.md)
- [SELinux and AppArmor scope note](../security/privilege-separation.md)
- [4.1.0 readiness register](../release/4.1.0-readiness.md) (published,
  validated historical evidence)

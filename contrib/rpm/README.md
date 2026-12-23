# Fedora RPM packaging

Maintainer notes for the Fedora 44/45/Rawhide and Atomic RPM recipes.
All packaging here is maintained statically; package builds and installs
belong to manual CI or a maintainer's Fedora/Mock environment.

## Files

- `i2pd.spec` is the stable Fedora spec for the latest `vX.Y.Z` release
  asset. The file keeps the canonical `i2pd.spec` name because Fedora
  packaging requires `<name>.spec`; the installed package, binary, paths
  and service keep the `i2pd` identity.
- `i2pd-git.spec` builds a rolling snapshot from the reviewed full main
  commit passed as `--define 'git_hash <full-sha>'`. It keeps the
  `archive/<git_hash>/openi2pd-<git_hash>.tar.gz` source URL and has no
  release checksum file.
- `source.sha256` pins the stable Source0 tarball and is installed as
  `Source1`. `%prep` runs `sha256sum -c` from `%{_sourcedir}` before
  `%autosetup`, so the tarball must be in `SOURCES` beside the checksum.
- `contrib/static/i2pd.spec` packages the prebuilt static musl binary
  produced by `contrib/static/build-musl.sh` and invoked through
  `contrib/static/package.sh rpm`.

## Source and version updates

1. Update `libi2pd/version.h`, the changelogs and the release metadata.
2. Fetch
   `https://github.com/daviduhden/openi2pd/releases/download/v<version>/openi2pd-<version>-source.tar.gz`
   and regenerate `contrib/rpm/source.sha256` from that exact asset:

   ```sh
   sha256sum openi2pd-4.1.0-source.tar.gz > contrib/rpm/source.sha256
   ```

3. Update `Version:` in both specs and add a `%changelog` entry. The
   stable `Version:` must match `libi2pd/version.h`; the git spec keeps
   the same product version with `Release: git%{git_hash}%{?dist}`.
4. Put the tarball and `source.sha256` in `~/rpmbuild/SOURCES` (or the
   Mock source directory) and run `rpmbuild -ba` / `mock` only in the
   designated manual packaging environment. For the git snapshot, run
   `spectool -g` with the same `git_hash` definition and supply the
   resulting archive.

## Build inputs and macros

The specs require Fedora 44/45/Rawhide with RPM 4.19+ native sysusers
handling, `systemd-rpm-macros`, `cmake >= 3.24`, `ninja-build`,
`gcc-c++ >= 13`, `zlib-devel >= 1.2.11`, `boost-devel >= 1.81`, the
Fedora `boost-json` and `boost-url` packages, `openssl-devel >= 3.0.2`,
`miniupnpc-devel >= 2.2.6`, `ncurses-devel`, Perl tooling, Git, and the
SELinux policy development packages.

- `%global _vpath_srcdir build` selects the repository's `build/` CMake
  entry point without overriding Fedora's `%cmake` source/build flags.
- `%cmake`, `%cmake_build`, `%cmake_install` and `%ctest` own the
  configure/build/install/test flow. `%check` runs only the offline
  `unit` CTest label with a 300 s timeout.
- Hardening comes from Fedora's `%cmake`/`%set_build_flags`; the specs do
  not pass `WITH_HARDENING=ON`, avoiding `_FORTIFY_SOURCE` redefinition.
- SELinux policy builds from `contrib/selinux/openi2pd.te`, `.if` and
  `.fc` with `%{selinuxtype}` `targeted` and `%{modulename}` `openi2pd`.
  The manual documentation source is `docs/packaging/SELINUX.md`.

## Subpackages

- `i2pd` (main): `/usr/bin/i2pd`, `/etc/i2pd` conffiles (including
  `subscriptions.txt`, `tunnels.conf.d/*.conf` and the README),
  `/etc/logrotate.d/i2pd`, read-only `/usr/share/i2pd/certificates`, the
  systemd unit, sysusers/tmpfiles policy, `i2pd.1`, README, changelog
  and the router licenses under `%{_licensedir}/i2pd/`. `/var/lib/i2pd`,
  `/run/i2pd` and `/var/log/i2pd` are created by the unit's
  StateDirectory/RuntimeDirectory/LogsDirectory and tmpfiles, not by RPM
  payload.
- `i2pd-tui`: `/usr/bin/i2pd-tui`, `i2pd-tui.1`, desktop entry, scalable
  SVG and 256 PNG icons, and its own license copy. It requires the main
  package at the same version/release and ships no service.
- `i2pd-tools`: the fifteen native tools plus `i2pdctl`, their manual
  pages, `README.i2pd-tools`, and the upstream tools license. It is
  independent of the daemon package, requires `perl`, recommends
  `openssl` for the `i2pdctl` TLS fallback, and rewrites `i2pdctl`'s
  shebang to `/usr/bin/perl` on the staged buildroot file so Fedora's
  Perl dependency generator runs.
- `i2pd-selinux`: noarch policy module; requires the matching main
  package and `selinux-policy-targeted`, and the main package pulls it
  only through the rich dependency when `selinux-policy-targeted` is
  installed. Scriptlets relabel and install/uninstall the module.
- `i2pd-doc`: noarch filtered `docs/` tree and `assets/branding/` from
  CMake, including `docs/LICENSE`, with its own license copy. It does
  not depend on the daemon. README and changelog remain in the main
  package.

There are intentionally no `libs` or `devel` packages: the build uses
`-DWITH_LIBRARY=OFF` and only internal static archives exist. There is
also no separate `snark` package because I2PSnark is integrated into the
router daemon. The git spec mirrors the subpackage split as
`i2pd-git-tui`, `i2pd-git-tools`, `i2pd-git-selinux` and `i2pd-git-doc`,
with its own `%{_docdir}/%{name}` and license directories.

## Fedora Atomic

The packages never own `/var` directories. On Fedora Atomic
(rpm-ostree) or bootc images, install or layer the RPMs, and let the
systemd unit's StateDirectory/RuntimeDirectory/LogsDirectory and the
shipped tmpfiles policy create the private runtime paths at boot or first
start. The rich dependency on `i2pd-selinux` avoids pulling SELinux
policy into containers where `selinux-policy-targeted` is absent. The
service path, configuration path, data path and service name remain the
upstream-compatible `i2pd` names.

The manual RPM/Atomic workflow builds a deterministic `git archive` source
archive from the checked-out main revision while the product version remains
4.1.0, writes a temporary matching checksum manifest, and never downloads or
re-points the published v4.1.0 asset. The tracked `source.sha256` and
`Source0` URL remain the official release authority; see
`docs/packaging/FEDORA.md` and `contrib/ci/README.md`.

## Static RPM

`contrib/static/i2pd.spec` consumes a prebuilt static binary as
`Source0: i2pd-%{_target_cpu}` from `contrib/static/package.sh`, accepts
the `ver`/`rel` definitions and the `%{srcdir}` source tree path, and
ships the daemon, configuration, certificates, man page, sysusers/
tmpfiles policy, standard systemd scriptlets, licenses and bundled
notices (`contrib/static/BUNDLED-NOTICES`). It keeps only
`debug_package %{nil}` for the prebuilt executable and does not disable
the remaining RPM install checks. The static branch remains a
maintainer path outside the default manual packaging job; no local
build, install or validation is implied by these notes.

# Fedora RPM packaging

Maintainer notes for the Fedora 44/45/Rawhide and Atomic RPM recipes.
All packaging here is maintained statically; package builds and installs
belong to manual CI or a maintainer's Fedora/Mock environment.

## Files

- `i2pd.spec` tracks the product version and requires the corresponding
  source archive. The file keeps the canonical `i2pd.spec` name because Fedora
  packaging requires `<name>.spec`; the installed package, binary, paths
  and service keep the `i2pd` identity.
- `i2pd-git.spec` builds a rolling snapshot from the reviewed full main
  commit passed as `--define 'git_hash <full-sha>'`. It keeps the
  `archive/<git_hash>/openi2pd-<git_hash>.tar.gz` source URL and has no
  release checksum file.
- `source.sha256` pins the last published source tarball and is installed as
  `Source1`. `%prep` checks the archive name against the version and
  runs `sha256sum -c` in the directory of `%{SOURCE0}`
  before `%autosetup`, so the tarball must be in `SOURCES` beside the
  checksum without relying on the deprecated `%{_sourcedir}` macro.
- `i2pd.rpmlintrc` filters only the intentional runtime `/var/log/i2pd`
  logrotate path; `contrib/ci/fedora-rpm-build.sh` passes it with
  `--rpmlintrc`. Package summaries and descriptions avoid technical terms
  that older rpmlint dictionaries flag, because newer rpmlint treats an
  unused filter as an error.
- `contrib/static/i2pd.spec` packages the prebuilt static musl binary
  produced by `contrib/static/build-musl.sh` and invoked through
  `contrib/static/package.sh rpm`.

## Source and version updates

1. Update `libi2pd/version.h`, the changelogs and the release metadata.
2. Fetch
   `https://github.com/daviduhden/openi2pd/releases/download/v<version>/openi2pd-<version>-source.tar.gz`
   and regenerate `contrib/rpm/source.sha256` from that exact asset:

   ```sh
   sha256sum openi2pd-<version>-source.tar.gz > contrib/rpm/source.sha256
   ```

   Do not run this step or edit the manifest until the exact release source
   archive exists and its digest has been independently verified. The
   tracked manifest pins the published 4.3.1 asset
   (`openi2pd-4.3.1-source.tar.gz`) following post-publication metadata run
   `53299564819`; update it only after a new release archive is published
   and its digest is verified.

3. Update `Version:` in both specs and add a `%changelog` entry. The
   stable `Version:` must match `libi2pd/version.h`; the git spec keeps
   the same product version with `Release: git%{git_hash}%{?dist}`.
4. Put the tarball and `source.sha256` in `~/rpmbuild/SOURCES` (or the
   Mock source directory) and run `rpmbuild -ba` / `mock` only in the
   designated manual packaging environment. For the git snapshot, run
   `spectool -g` with the same `git_hash` definition and supply the
   resulting archive.

## Build inputs and macros

For sources with the optional clients, use `--with mail` or `--with irc`
to build separate interactive packages. Add `--with openpgp` to a Mail
build to replace the plain `-mail` package with `i2pd-mail-openpgp` or
`i2pd-git-mail-openpgp`, requiring `pkgconfig(gpgme)` 2.3.1+ below 3 and
the `gnupg2` engine from 2.4.6 below 3; Fedora 44's current 2.0.1-6.fc44
backport is below that floor.
Add `--with otr` to an IRC build to require libotr 4.1.1 or later in the
4.x series and libgcrypt. The default build leaves all four switches off.
See the [Fedora client package notes](../../docs/packaging/FEDORA.md#optional-client-builds).

The specs require Fedora 44/45/Rawhide with RPM 4.19+ native sysusers
handling, `systemd-rpm-macros`, `pkgconfig(systemd)` (provided by the
Fedora `systemd` package and required by `%{?selinux_requires}`), and
`systemd-devel` for development headers, `cmake >= 3.24`, `ninja-build`,
`gcc-c++ >= 13`, `zlib-devel >= 1.2.11`, `boost-devel >= 1.81`, the
Fedora `boost-json` and `boost-url` packages, `openssl-devel >= 3.0.2`,
`miniupnpc-devel >= 2.2.6`, `ncurses-devel`, `desktop-file-utils`,
Perl tooling, Git, `policycoreutils`, and the SELinux policy development
packages (`checkpolicy`, `selinux-policy-devel`). Keep
`%{?selinux_requires}` and the explicit `pkgconfig(systemd)`
BuildRequires; Fedora 44+ ships `systemd.pc` in the `systemd` package,
not in `systemd-devel`, so systemd-devel alone does not satisfy the
buildroot check.

- `%global _vpath_srcdir build` selects the repository's `build/` CMake
  entry point without overriding Fedora's `%cmake` source/build flags.
- `%cmake`, `%cmake_build`, `%cmake_install` and `%ctest` own the
  configure/build/install/test flow. `%check` runs only the offline
  `unit` CTest label with a 300 s timeout, `--no-tests=error` and a
  temporary OpenSSL configuration that includes `/etc/ssl/openssl.cnf`
  and sets `rh-allow-sha1-signatures = yes` for the legacy DSA-SHA1
  interoperability fixtures. The override is scoped to `%check` and does
  not alter the system crypto policy.
- Hardening comes from Fedora's `%cmake`/`%set_build_flags`; the specs do
  not pass `WITH_HARDENING=ON`, avoiding `_FORTIFY_SOURCE` redefinition.
- SELinux policy builds from `contrib/selinux/openi2pd.te`, `.if` and
  `.fc` with `%{selinuxtype}` `targeted` and `%{modulename}` `openi2pd`.
  The manual documentation source is `docs/packaging/SELINUX.md`. The
  loadable module carries port types only; default port labels are
  applied by the `i2pd-selinux` scriptlet with idempotent `semanage port`
  calls guarded by `selinuxenabled`, command availability and the
  targeted policy store. Missing tools, disabled SELinux and image
  builds skip or warn instead of aborting installation. No `%ghost`
  `/var` path is packaged.
- `i2pd-git.spec` is a local maintainer snapshot recipe keyed by the
  reviewed full `git_hash`; its `Version`/`Release` scheme and source
  URL are coordinated with `tools/scripts/update-packaging-metadata.pl`
  and are not a Fedora-submission versioning claim. Aligning it with
  Fedora snapshot caret-version guidance requires updating the metadata
  checker and release tests together.

## Subpackages

- `i2pd` (main): `/usr/bin/i2pd`, `/etc/i2pd` conffiles (including
  `subscriptions.txt`, `tunnels.conf.d/*.conf` and the
  `%config(noreplace)` README), `/etc/logrotate.d/i2pd`, read-only
  `/usr/share/i2pd/certificates`, the systemd unit, declarative
  `/usr/lib/sysusers.d/i2pd.conf` and `/usr/lib/tmpfiles.d/i2pd.conf`
  policy, `i2pd.1`, README, changelog and the router licenses under
  `%{_licensedir}/i2pd/`. `/var/lib/i2pd`, `/run/i2pd` and
  `/var/log/i2pd` are created by the unit's
  StateDirectory/RuntimeDirectory/LogsDirectory and
  `%tmpfiles_create i2pd.conf`, not by RPM payload or ghost entries. The
  spec requires `systemd` for its macros and scriptlets. Note that
  `/etc/i2pd/subscriptions.txt` is a packaged sample; the live
  subscription store is under the data directory.
- `i2pd-tui`: `/usr/bin/i2pd-tui`, `i2pd-tui.1`, desktop entry,
  `openi2pd.metainfo.xml` AppStream metadata, scalable SVG and 256 PNG
  icons, and its own license copy. It requires
  `%{name}%{?_isa}` at the same version/release plus `hicolor-icon-theme`,
  conflicts with `i2pd-git-tui`, and ships no service.
- `i2pd-tools`: the fifteen native tools plus `i2pdctl`, their manual
  pages, `README.i2pd-tools`, the upstream tools license plus the
  project `LICENSE.openi2pd` and `NOTICE` copies. It is independent of
  the daemon package, requires `perl-interpreter`, recommends `openssl`
  and `perl(IO::Socket::SSL)` for the `i2pdctl` TLS fallback, conflicts
  with `i2pd-git-tools`, co-owns `%{_docdir}/%{name}`, and rewrites
  `i2pdctl`'s shebang to `/usr/bin/perl` on the staged buildroot file so
  Fedora's Perl dependency generator runs.
- `i2pd-selinux`: noarch policy module; requires the matching main
  package and `selinux-policy-targeted`, with `Requires(post)` for the
  policy base and tooling, conflicts with `i2pd-git-selinux`, and the
  main package pulls it only through the rich dependency when
  `selinux-policy-targeted` is installed. Scriptlets relabel, install or
  uninstall the module, and apply/remove guarded default port labels.
- `i2pd-mail` or `i2pd-mail-openpgp` (and the `i2pd-git-` equivalents):
  selected only with `--with mail`; `--with mail --with openpgp` builds
  the protected variant with the system GPGME provider and requires
  `gnupg2` 2.4.6+ below 3. Both variants own the same `i2pd-mail`
  executable and manual and declare conflicts across the plain/protected
  and stable/git packages.
- `i2pd-doc`: noarch filtered `docs/` tree and `assets/branding/` from
  CMake, including `docs/LICENSE`, with its own license copy and
  co-owned `%{_docdir}/%{name}` directory. It conflicts with
  `i2pd-git-doc` and does not depend on the daemon. README and
  changelog remain in the main package.

There are intentionally no `libs` or `devel` packages: the build uses
`-DWITH_LIBRARY=OFF` and only internal static archives exist. There is
also no separate `snark` package because I2PSnark is integrated into the
router daemon. The git spec mirrors the subpackage split as
`i2pd-git-tui`, `i2pd-git-tools`, `i2pd-git-selinux` and `i2pd-git-doc`,
with its own `%{_docdir}/%{name}` and license directories and reciprocal
`Conflicts` against the stable subpackages. `%check` runs the offline
`unit` CTest label with `--no-tests=error`, validates the installed
desktop entry with `desktop-file-validate` and validates
`openi2pd.metainfo.xml` with `appstreamcli validate --no-net` when
`appstreamcli` is already available.

## Fedora Atomic

The packages never own `/var` directories or ghost entries. On Fedora
Atomic (rpm-ostree) or bootc images, install or layer the RPMs, and let
the systemd unit's StateDirectory/RuntimeDirectory/LogsDirectory and the
shipped `/usr/lib/tmpfiles.d/i2pd.conf` policy create the private runtime
paths at boot or first start. The rich dependency on `i2pd-selinux`
avoids pulling SELinux policy into containers where
`selinux-policy-targeted` is absent. Policy scriptlets are
transaction-safe: the port-label helper skips when SELinux or the
policy store is unavailable and never fails the image build; add default
or custom labels with `semanage port` in the image/deployment when
disabling `openi2pd_bind_unreserved_ports`. The bootc validation helper
cleans package-manager and runtime residue before
`bootc container lint --fatal-warnings`, uses `/usr/libexec` and
`/usr/lib/systemd/system` instead of `/usr/local` or `/etc/systemd`, and
verifies the package payload, default-disabled service, SELinux labels
and `rpm -V` state. The service path, configuration path, data path and
service name remain the upstream-compatible `i2pd` names.

The VM helpers record `host-diagnostics.txt`. The traditional Cloud VM
falls back to slow TCG when `/dev/kvm` is absent; the bootc/Atomic VM
requires KVM by default and fails with environment diagnostics unless
the caller explicitly sets `ATOMIC_VM_ALLOW_TCG=1` for a slow TCG run.
Disable the optional VM jobs through the manual workflow input on
non-KVM hosted runners; never infer VM validation from the container
build jobs.

The manual RPM/Atomic workflow builds a deterministic `git archive` source
archive from the checked-out main revision, writes a temporary matching
checksum manifest and leaves the published source asset unchanged.
The stable and git spec `%prep` blocks
explicitly fail with a clear diagnostic if the source archive lacks
`contrib/selinux/openi2pd.{te,if,fc}` or `docs/packaging/SELINUX.md`.
The published 4.3.1 source archive contains both and its post-publication
`source.sha256` matches that archive (metadata run `53299564819`). The
historical 4.3.0 archive also contained both. Pre-release CI uses a
temporary manifest without modifying the tracked checksum. Keep the SELinux
subpackage and checksum check enabled. See
`docs/packaging/FEDORA.md` and `contrib/ci/README.md`. The Mock job uses a
larger timeout and captures container/mock build logs and an explicit
no-RPMs diagnostic on failure; its tracked `source.sha256` is not modified
either.

## Static RPM

`contrib/static/i2pd.spec` consumes a prebuilt static binary as
`Source0: i2pd-%{_target_cpu}` from `contrib/static/package.sh`, accepts
the `ver`/`rel` definitions and the `%{srcdir}` source tree path, and
ships the daemon, configuration, certificates, man page, declarative
`i2pd.conf` sysusers/tmpfiles policy, standard systemd scriptlets,
`%config(noreplace)` tunnel README, licenses and bundled notices
(`contrib/static/BUNDLED-NOTICES`). It keeps only `debug_package %{nil}`
for the prebuilt executable and does not disable the remaining RPM
install checks. The static branch remains a maintainer path outside the
default manual packaging job; no local build, install or validation is
implied by these notes, and it is not a Fedora submission-compliance
claim.

## Validation status

The historical manual Fedora run `51415543068` failed on the loadable
SELinux port label syntax, the missing `pkgconfig(systemd)` build dependency
for `%{?selinux_requires}`, and the absence of KVM on the hosted runner.
[Run 52054829416](https://github.com/daviduhden/openi2pd/actions/runs/52054829416)
passed the Fedora 44, 45 and Rawhide builds, Mock rebuild and SELinux
policy compilation on `083c2f235`. The Cloud and bootc VM jobs were
skipped. Enforcement, booted upgrades and rollback remain unverified.

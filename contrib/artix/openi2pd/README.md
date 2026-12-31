<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd base package (Artix Linux)

This directory builds the stable 4.2.0 base packages for Artix without a
systemd dependency:

- `openi2pd`: router daemon, configuration/certificates, logrotate
  fragment, `i2pd.1`, `sysusers.d`/`tmpfiles.d` policy, license and notice
  in `/usr/share/licenses/openi2pd/`.
- `openi2pd-tui`: TUI binary, manual, desktop entry, icons and license;
  candidate 4.3 sources also install
  `/usr/share/metainfo/openi2pd.metainfo.xml` (the pinned 4.2.0 source
  keeps the 4.2.0 payload).
- `openi2pd-tools`: native tools, `i2pdctl`, manuals, tools README and
  tools license; independent of the daemon and requiring `perl`.
- `openi2pd-doc`: filtered docs, branding assets, README/changelog,
  preserved LICENSE/NOTICE files and documentation license/notice copies.

The source archive is the official v4.2.0 release asset with the same
SHA-256 as `contrib/rpm/source.sha256` and the recipe's `PKGBUILD`. The
build uses CMake/Ninja with
`WITH_LIBRARY=OFF`, `I2PD_SERVICE_MANAGER=none`, and installs no `/var`
state directories. There are no `libs`, `devel` or `snark` packages;
I2PSnark is integrated into the daemon. The base package installs the canonical
`/usr/lib/sysusers.d/i2pd.conf` and `/usr/lib/tmpfiles.d/i2pd.conf` snippets
from the release archive and depends on Artix `esysusers` and `etmpfiles`;
their pacman hooks create
the `i2pd` account and private directories without systemd. No service is
installed or started by this package. Install one of the service packages
(`openi2pd-openrc`, `openi2pd-runit`, `openi2pd-s6` or `openi2pd-dinit`)
separately and enable it with the local init system.

## Local validation and use

```sh
cd contrib/artix/openi2pd
makepkg --printsrcinfo > /tmp/openi2pd.SRCINFO
diff -u .SRCINFO /tmp/openi2pd.SRCINFO
namcap PKGBUILD
makepkg --syncdeps --cleanbuild
namcap openi2pd-4.2.0-1-x86_64.pkg.tar.zst \
  openi2pd-tui-4.2.0-1-x86_64.pkg.tar.zst \
  openi2pd-tools-4.2.0-1-x86_64.pkg.tar.zst \
  openi2pd-doc-4.2.0-1-any.pkg.tar.zst
sudo pacman -U ./openi2pd-4.2.0-1-x86_64.pkg.tar.zst \
  ./openi2pd-tui-4.2.0-1-x86_64.pkg.tar.zst \
  ./openi2pd-tools-4.2.0-1-x86_64.pkg.tar.zst \
  ./openi2pd-doc-4.2.0-1-any.pkg.tar.zst
sudo pacman -Rns openi2pd-doc openi2pd-tools openi2pd-tui openi2pd
```

Use an Artix `artools`/`artix-chroot` clean chroot or an equivalent
disposable environment (or a configured `devtools`/`makechrootpkg` Artix
workflow) for distribution-style validation; ordinary makepkg validation
and namcap checks must pass before any publication. Rebuild for a new
version and upgrade with `pacman -U`; edited configuration produces the
normal `.pacnew`/`.pacsave` behavior. `prepare()` verifies the archive
paths, `build()` uses the makepkg `CPPFLAGS`/`CFLAGS`/`CXXFLAGS`/`LDFLAGS`
and staging directories, and `check()` runs the CTest `unit` label.

## Updating and AUR notes

Update `pkgver`/URL and `sha256sums` from the official release asset (never
use `SKIP` for the stable archive), keep the build options and dependencies
aligned with current Artix package names, and regenerate
`makepkg --printsrcinfo > .SRCINFO` after metadata changes. The service
packages are separate directories and share the release archive rather than
duplicating source files. AUR or repository publication is a separate
maintainer action; these files do not publish anything.

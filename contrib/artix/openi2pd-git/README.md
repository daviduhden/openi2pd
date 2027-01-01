<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd-git base packages (Artix Linux)

This directory builds rolling git packages for OpenI2Pd on Artix without a
systemd dependency. The split packages mirror the stable base layout and
provide and conflict with its names:

- `openi2pd-git` is the router daemon and base configuration/certificates,
  with `sysusers.d`/`tmpfiles.d` policy applied by Artix `esysusers` and
  `etmpfiles`.
- `openi2pd-git-tui`, `openi2pd-git-tools` and `openi2pd-git-doc` provide
  the corresponding stable subpackage names and conflict with them; the doc
  package preserves LICENSE/NOTICE and documentation license/notice copies.
- `openi2pd-git` provides `openi2pd`, so the `openi2pd-openrc`,
  `openi2pd-runit`, `openi2pd-s6` and `openi2pd-dinit` service packages can
  be used with the git base; check upstream service-file changes when
  switching variants.

The source is the `openi2pd` git repository pinned to the reviewed commit in
the `#commit=` source fragment, with no fixed source checksum (`SKIP`). The
reviewed commit and static `pkgver` pin remain unchanged during 4.3.1
preparation until a reviewed refresh is published.
`pkgver()` removes the `v` tag prefix and emits
`RELEASE.rREVISION.gHASH` during a build; the static `pkgver` and `.SRCINFO`
hold the product release base used by metadata synchronization. Refresh
the pinned commit only after reviewing a new upstream revision. The build
uses CMake/Ninja with `WITH_LIBRARY=OFF` and `I2PD_SERVICE_MANAGER=none`,
installs no `/var` directories and starts no service. `esysusers`/`etmpfiles`
hooks handle the account and private directories; the package has no
systemd unit or libsystemd requirement.

## Local validation and use

```sh
cd contrib/artix/openi2pd-git
makepkg --printsrcinfo > /tmp/openi2pd-git.SRCINFO
diff -u .SRCINFO /tmp/openi2pd-git.SRCINFO
namcap PKGBUILD
makepkg --syncdeps --cleanbuild
namcap openi2pd-git-*.pkg.tar.zst
sudo pacman -U ./openi2pd-git-*.pkg.tar.zst
sudo pacman -Rns openi2pd-git-doc openi2pd-git-tools \
  openi2pd-git-tui openi2pd-git
```

Remove the stable package family before switching to the git family, or
install matching packages in one pacman transaction so the
provides/conflicts relationships are resolved. Rebuild and upgrade the git
packages with `pacman -U`; normal pacman upgrade rules apply. Validate in
an Artix `artools`/`artix-chroot` clean chroot or disposable environment
(or a configured `devtools`/`makechrootpkg` Artix workflow); namcap and
CTest `unit` checks must pass before publication. `check()` runs the CTest
`unit` label, and `build()` respects
`CPPFLAGS`/`CFLAGS`/`CXXFLAGS`/`LDFLAGS`, `CARCH` availability checks and
`srcdir`/`pkgdir` staging.

## AUR maintenance notes

Do not commit merely for an upstream commit: `pkgver()` derives the new
version during makepkg. Regenerate `makepkg --printsrcinfo > .SRCINFO`
when PKGBUILD metadata changes, keep dependencies in sync with the stable
base recipe and current Artix package names, and use
`provides`/`conflicts` rather than `replaces`. These files are maintained
in-tree and do not publish to the AUR or an Artix repository.

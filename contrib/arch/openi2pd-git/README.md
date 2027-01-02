<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd-git on Arch Linux

This directory contains the rolling git PKGBUILD for OpenI2Pd on Arch Linux. It mirrors
the stable split package layout and provides/conflicts with the stable
packages. It is maintained in-tree and is not claimed to be published in
the AUR or in an Arch Linux official repository.

## Package split

- `openi2pd-git`: router daemon, configuration/certificates, systemd unit,
  sysusers/tmpfiles policy, logrotate fragment, manual page and licenses.
- `openi2pd-git-tui`: TUI binary, manual page, desktop entry, icons,
  license copy and `/usr/share/metainfo/openi2pd.metainfo.xml`; depends on
  the exact `openi2pd-git` build.
- `openi2pd-git-tools`: native tools, `i2pdctl`, manuals, tools README and
  tools license; independent of the router package and requires `perl`.
- `openi2pd-git-doc`: documentation and branding assets, preserving the
  packaged LICENSE/NOTICE files and documentation license/notice copies.

The recipe is pinned to reviewed main commit
`3d8f7e374bd3ab1b7aee531d4a3180c969fea5a8` and mirrors the 4.3.1 payload.
The git sources contain no library/development package split and no
separate `snark` package. The build uses `WITH_LIBRARY=OFF` and I2PSnark is
integrated into the daemon. No `/var` directories are installed by the
package. The Arch systemd hooks apply `sysusers.d`/`tmpfiles.d`; no
service is enabled or started at install time.

## Versioning and local validation

`pkgver()` derives `RELEASE.rREVISION.gHASH` from the nearest annotated
release tag (the `v` prefix is removed). The source array is pinned to the
reviewed commit in the `#commit=` fragment; refresh that fragment only
after reviewing a new upstream revision. The committed `pkgver` holds the
product release base for metadata synchronization and `.SRCINFO`; makepkg's
`pkgver()` computes the VCS version at build time. The checksum is `SKIP`
only because this is a pinned VCS source; no hash is invented for it.

```sh
cd contrib/arch/openi2pd-git
makepkg --printsrcinfo > /tmp/openi2pd-git.SRCINFO
diff -u .SRCINFO /tmp/openi2pd-git.SRCINFO
namcap PKGBUILD
makepkg --syncdeps --cleanbuild
namcap openi2pd-git-*.pkg.tar.zst
```

Use `pkgctl build` or `makechrootpkg`/`extra-x86_64-build` with a configured
clean chroot for distribution-style validation. `prepare()` verifies the
expected source paths, `build()` configures the CMake/Ninja graph with
`I2PD_SERVICE_MANAGER=systemd`, and `check()` runs the CTest `unit` label.
The local build itself does not fetch network resources beyond the source
archive/dependency installation performed by makepkg.

## Install, upgrade and remove

```sh
sudo pacman -U ./openi2pd-git-*.pkg.tar.zst
sudo pacman -Rns openi2pd-git-doc openi2pd-git-tools \
  openi2pd-git-tui openi2pd-git
```

`openi2pd-git` and its split packages provide/conflict with the stable
`openi2pd` package family (and conflict with the unrelated upstream `i2pd`
packages that install the same paths). Remove the stable family before
switching to the git family, or let pacman resolve the conflict when
installing the matching git packages. Rebuild and upgrade the git packages
with `pacman -U`; normal pacman upgrade rules apply. Enable and start
`i2pd.service` explicitly after reviewing the configuration; installation
never starts it. Configuration edits produce normal `.pacnew`/`.pacsave`
files.

## AUR maintenance notes

- Do not commit merely to bump `pkgver` for an upstream commit; `pkgver()`
  updates it during makepkg. Commit when PKGBUILD metadata changes and
  regenerate `.SRCINFO` with `makepkg --printsrcinfo > .SRCINFO`.
- Keep dependencies aligned with the stable recipe and check `namcap`
  output against current Arch packages, including the runtime libraries
  linked by the TUI and tools packages.
- Use `provides`/`conflicts` against the stable split packages; avoid
  unnecessary `replaces` entries.
- AUR submission or publication is a separate maintainer action and is not
  performed by these files.

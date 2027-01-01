<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# OpenI2Pd on Arch Linux

This directory contains the native pacman/makepkg recipe for OpenI2Pd.
The recipe is prepared for the 4.3.1 release but remains pinned to the
published 4.3.0 source archive and checksum until that release asset is
published and verified. It is maintained in-tree and is not claimed to be
published in the AUR or in an Arch Linux official repository.

## Package split

- `openi2pd`: `/usr/bin/i2pd`, default configuration and certificates,
  systemd unit, sysusers/tmpfiles policy, logrotate fragment, `i2pd.1` and
  the router license/notice in `/usr/share/licenses/openi2pd/`.
- `openi2pd-tui`: `/usr/bin/i2pd-tui`, its manual page, desktop entry,
  hicolor icons and its license copy; the 4.3.1 update also installs
  `/usr/share/metainfo/openi2pd.metainfo.xml`, while the tracked 4.3.0
  source retains the 4.3.0 payload.
- `openi2pd-tools`: the native auxiliary tools, `i2pdctl`, their manual
  pages, tools README and upstream tools license. It is independent of the
  daemon package and depends on `perl`.
- `openi2pd-doc`: the filtered documentation tree, branding assets,
  README/changelog, preserved LICENSE/NOTICE files and documentation
  license/notice copies.

There are no `libs`, `devel` or `snark` packages: the build uses
`WITH_LIBRARY=OFF` and I2PSnark is integrated into the daemon.
The build installs no `/var` state directories. The systemd unit,
`/usr/lib/sysusers.d/i2pd.conf` and
`/usr/lib/tmpfiles.d/i2pd.conf` create the service account and
directories without starting the daemon. Arch's systemd pacman hooks apply
the policy; package installation does not enable or start `i2pd.service`.

Configuration under `/etc/i2pd` and `/etc/logrotate.d/i2pd` is listed in
`backup`, so local edits survive upgrades and produce `.pacnew` files as
usual. No AppArmor or SELinux policy is installed by this recipe, and no
systemd link library is required beyond the packaged unit and
sysusers/tmpfiles snippets. The default configuration is copied only by
the package; enable and start the service explicitly after reviewing it.

## Local validation

Run from this directory on an Arch/Arch-based build host. The build
functions use only the local release archive and installed dependencies;
they perform no network fetch or host installation. The artifact names
below show the expected 4.3.1 build after the post-publication version
bump; the tracked recipe still builds the pinned 4.3.0 asset.

```sh
cd contrib/arch/openi2pd
makepkg --printsrcinfo > /tmp/openi2pd.SRCINFO
diff -u .SRCINFO /tmp/openi2pd.SRCINFO
namcap PKGBUILD
makepkg --syncdeps --cleanbuild
namcap openi2pd-4.3.1-1-x86_64.pkg.tar.zst \
  openi2pd-tui-4.3.1-1-x86_64.pkg.tar.zst \
  openi2pd-tools-4.3.1-1-x86_64.pkg.tar.zst \
  openi2pd-doc-4.3.1-1-any.pkg.tar.zst
```

A clean-chroot build can be run with the Arch devtools command
`pkgctl build` (or `makechrootpkg`/`extra-x86_64-build` against a
configured clean chroot). Recursive source checks in `prepare()`, CTest
unit tests in `check()` and package-content checks by namcap are expected
to pass before publication. See `../openi2pd-git/README.md` for the rolling
git variant.

## Install, upgrade and remove

```sh
sudo pacman -U ./openi2pd-4.3.1-1-x86_64.pkg.tar.zst \
  ./openi2pd-tui-4.3.1-1-x86_64.pkg.tar.zst \
  ./openi2pd-tools-4.3.1-1-x86_64.pkg.tar.zst \
  ./openi2pd-doc-4.3.1-1-any.pkg.tar.zst
sudo systemctl enable --now i2pd.service
sudo pacman -Rns openi2pd-doc openi2pd-tools openi2pd-tui openi2pd
```

Rebuild packages for a new version and install them with `pacman -U`; the
normal pacman upgrade rules apply, including `.pacnew` review for edited
configuration. Replacing the package does not change the enabled/disabled
state of `i2pd.service`. Uninstalling preserves locally modified files as
`.pacsave` unless removed with the package database.

## AUR maintenance notes

1. Update `pkgver` and the release asset URL after a published vX.Y.Z
   release, then update `sha256sums` from the official asset. Never use
   `SKIP` for the stable archive; during 4.3.1 preparation the tracked
   value remains the 4.3.0 asset checksum matching
   `contrib/rpm/source.sha256` until publication.
2. Review dependencies against current Arch package metadata with
   `pacman -Si` and `namcap`.
3. Regenerate `makepkg --printsrcinfo > .SRCINFO` after every metadata
   change and keep it in sync with `PKGBUILD`.
4. The git variant is implemented separately in `../openi2pd-git` and
   declares the stable package names in `provides`/`conflicts`; do not add
   unnecessary `replaces` entries.
5. Submitting or updating an AUR package requires the maintainer's own AUR
   credentials and review. These in-tree files do not perform publication.

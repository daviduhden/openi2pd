<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd-openrc (Artix Linux)

Data-only OpenRC service package for OpenI2Pd. It depends on `openi2pd` and
`openrc`, conflicts with the other `init-openi2pd` providers and with the
upstream `i2pd` OpenRC package, and installs only:

- `/etc/init.d/i2pd` from `contrib/openrc/i2pd.openrc`, adapted on the
  staged copy from `#!/sbin/openrc-run` to Artix's
  `#!/usr/bin/openrc-run`; the canonical source file is not duplicated or
  modified in the archive.
- `/etc/conf.d/i2pd` from `contrib/openrc/conf.d/i2pd` (listed in
  `backup` so administrator edits are preserved with `.pacnew`).
- `/usr/share/licenses/openi2pd-openrc/LICENSE`.

The package does not enable or start the service. Install
`openi2pd`/`openi2pd-git` and this package, review `/etc/i2pd/i2pd.conf`
and `/etc/conf.d/i2pd`, then use `rc-update add i2pd default` and
`rc-service i2pd start`. The account and private directories come from the
base package's Artix `esysusers`/`etmpfiles` files; the OpenRC runscript
also creates `/run/i2pd`, `/var/lib/i2pd` and `/var/log/i2pd` with private
modes on start.

## Local validation and use

The artifact names below show the expected 4.3.1 build after the
post-publication version bump; the tracked recipe remains pinned to the
4.3.0 source archive until then.

```sh
cd contrib/artix/openi2pd-openrc
makepkg --printsrcinfo > /tmp/openi2pd-openrc.SRCINFO
diff -u .SRCINFO /tmp/openi2pd-openrc.SRCINFO
namcap PKGBUILD
makepkg --syncdeps --cleanbuild
namcap openi2pd-openrc-4.3.1-1-any.pkg.tar.zst
sudo pacman -U ./openi2pd-openrc-4.3.1-1-any.pkg.tar.zst
sudo pacman -Rns openi2pd-openrc
```

Use an Artix `artools`/`artix-chroot` clean chroot or disposable
environment for package validation; no package build, chroot run or service
start is performed by these files. Upgrade by rebuilding for a new
`pkgver`/`pkgrel` and installing with `pacman -U`; `/etc/conf.d/i2pd` is in
`backup` for normal `.pacnew` handling. For a new release update `pkgver`,
source URL and `sha256sums` from the official asset after publication while
keeping the tracked 4.3.0 pin until then, keep the copied
upstream paths synchronized, and regenerate `.SRCINFO` with
`makepkg --printsrcinfo > .SRCINFO`. AUR/repository publication is not
implied.

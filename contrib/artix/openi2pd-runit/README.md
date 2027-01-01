<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd-runit (Artix Linux)

Data-only runit service package for OpenI2Pd. It depends on `openi2pd` and
`runit`, conflicts with the other `init-openi2pd` providers and with the
upstream `i2pd` runit package, and installs only:

- `/etc/runit/sv/i2pd/{run,finish}` and
  `/etc/runit/sv/i2pd/log/{run,config}` from the release archive's
  `contrib/runit/i2pd` tree, preserving executable modes.
- `/usr/share/licenses/openi2pd-runit/LICENSE`.

The scripts use `/usr/bin/chpst`, `/usr/bin/svlogd`, `/usr/bin/install`,
`/bin/sleep` and the `i2pd` account from the base package's Artix
`esysusers`/`etmpfiles` policy. The package does not create a service link
or start the service. After reviewing the configuration, link
`/etc/runit/sv/i2pd` into the active runsvdir (for example
`ln -s /etc/runit/sv/i2pd /etc/runit/runsvdir/default/i2pd`) according to
the local Artix runit layout; use `sv` to control it. Stop is the router's
prompt SIGTERM ordered shutdown; use the documented SIGINT path before
`sv down` when a transit-tunnel drain is required.

## Local validation and use

The artifact names below show the expected 4.3.1 build after the
post-publication version bump; the tracked recipe remains pinned to the
4.3.0 source archive until then.

```sh
cd contrib/artix/openi2pd-runit
makepkg --printsrcinfo > /tmp/openi2pd-runit.SRCINFO
diff -u .SRCINFO /tmp/openi2pd-runit.SRCINFO
namcap PKGBUILD
makepkg --syncdeps --cleanbuild
namcap openi2pd-runit-4.3.1-1-any.pkg.tar.zst
sudo pacman -U ./openi2pd-runit-4.3.1-1-any.pkg.tar.zst
sudo pacman -Rns openi2pd-runit
```

Validate in an Artix `artools`/`artix-chroot` clean chroot or disposable
environment; these files do not build, install or start services locally.
Upgrade by rebuilding for a new `pkgver`/`pkgrel` and installing with
`pacman -U`. Update `pkgver`, source URL and `sha256sums` from the official
release asset after publication for a new release while keeping the tracked
4.3.0 pin until then, keep the upstream `contrib/runit/i2pd`
paths in sync, and regenerate `.SRCINFO` with
`makepkg --printsrcinfo > .SRCINFO`. No AUR or repository publication is
implied.

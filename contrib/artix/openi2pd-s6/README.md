<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd-s6 (Artix Linux)

Data-only s6-rc service package for OpenI2Pd. It depends on `openi2pd`,
`execline`, `s6` and `s6-rc`, conflicts with the other `init-openi2pd`
providers and with the upstream `i2pd` s6 package, and installs only:

- `/etc/s6/sv/i2pd/` from the release archive's
  `contrib/s6-rc/source/i2pd` definition: executable `run` and `finish`,
  plus `type`, `down-signal`, `timeout-kill` and `timeout-finish`. The
  optional generic `dependencies.d/base` marker is omitted so the package
  does not require a local `base` bundle (matching
  `I2PD_S6RC_BASE_DEPENDENCY=OFF` in CMake's Artix s6 selection).
- `/usr/share/licenses/openi2pd-s6/LICENSE`.

This is the canonical s6-rc source form, not the plain `contrib/s6`
service directory; it is installed under Artix's `/etc/s6/sv` source
layout. Compile/activate it through the local s6-rc workflow after
installation; the package does not enable or start it. The run script
creates the private runtime/data directories, drops to `i2pd` with
`s6-setuidgid`, applies `s6-softlimit -o 8192` and logs to syslog. The
account and default directories also come from the base package's Artix
`esysusers`/`etmpfiles` policy. `down-signal` is `INT` and `timeout-kill`
is `660000` ms to match the router's graceful drain budget.

## Local validation and use

The artifact names below show the expected 4.3.1 build after the
post-publication version bump; the tracked recipe remains pinned to the
4.3.0 source archive until then.

```sh
cd contrib/artix/openi2pd-s6
makepkg --printsrcinfo > /tmp/openi2pd-s6.SRCINFO
diff -u .SRCINFO /tmp/openi2pd-s6.SRCINFO
namcap PKGBUILD
makepkg --syncdeps --cleanbuild
namcap openi2pd-s6-4.3.1-1-any.pkg.tar.zst
sudo pacman -U ./openi2pd-s6-4.3.1-1-any.pkg.tar.zst
sudo pacman -Rns openi2pd-s6
```

Validate in an Artix `artools`/`artix-chroot` clean chroot or disposable
environment; the package is data-only and no service is started here.
Upgrade by rebuilding for a new `pkgver`/`pkgrel` and installing with
`pacman -U`. Update `pkgver`, source URL and `sha256sums` from the official
release asset after publication while keeping the tracked 4.3.0 pin until
then, keep the upstream `contrib/s6-rc/source/i2pd` paths
synchronized, and regenerate `.SRCINFO` with
`makepkg --printsrcinfo > .SRCINFO`. No AUR or repository publication is
implied.

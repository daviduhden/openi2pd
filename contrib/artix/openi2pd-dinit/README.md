<!--
See the LICENSE file at the top of the project tree for copyright
and license details.
-->

# openi2pd-dinit (Artix Linux)

Data-only dinit service package for OpenI2Pd. It depends on `openi2pd` and
`dinit>=0.19`, conflicts with the other `init-openi2pd` providers and with
the upstream `i2pd` dinit package, and installs only:

- `/etc/dinit.d/i2pd` from the release archive's `contrib/dinit/i2pd`.
- `/usr/share/licenses/openi2pd-dinit/LICENSE`.

The service description runs the foreground router as `i2pd`, captures
stdout/stderr into `/var/log/i2pd/i2pd.log`, requests `SIGINT` with a
660-second stop window, restarts on failure with the same five-in-300 s
limit as the systemd unit, and uses `/var/lib/i2pd` as its working
directory. The base package's Artix `esysusers`/`etmpfiles` policy creates
the `i2pd` account and `/var/lib/i2pd` and `/var/log/i2pd`; the service is
not enabled or started at install. Enable it with the local Artix dinit
workflow after reviewing the configuration, for example
`dinitctl enable i2pd`, `dinitctl start i2pd`, `dinitctl status i2pd`
and `dinitctl stop i2pd` according to the installed Artix dinit setup.

## Local validation and use

The artifact names below show the expected 4.3.1 build after the
post-publication version bump; the tracked recipe remains pinned to the
4.3.0 source archive until then.

```sh
cd contrib/artix/openi2pd-dinit
makepkg --printsrcinfo > /tmp/openi2pd-dinit.SRCINFO
diff -u .SRCINFO /tmp/openi2pd-dinit.SRCINFO
namcap PKGBUILD
makepkg --syncdeps --cleanbuild
namcap openi2pd-dinit-4.3.1-1-any.pkg.tar.zst
sudo pacman -U ./openi2pd-dinit-4.3.1-1-any.pkg.tar.zst
sudo pacman -Rns openi2pd-dinit
```

Validate in an Artix `artools`/`artix-chroot` clean chroot or disposable
environment; these files do not build, install or start services locally.
Upgrade by rebuilding for a new `pkgver`/`pkgrel` and installing with
`pacman -U`. Update `pkgver`, source URL and `sha256sums` from the official
release asset after publication for a new release while keeping the tracked
4.3.0 pin until then, keep the upstream `contrib/dinit/i2pd`
path synchronized, and regenerate `.SRCINFO` with
`makepkg --printsrcinfo > .SRCINFO`. No AUR or repository publication is
implied.

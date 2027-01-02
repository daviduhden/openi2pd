<!--
See the LICENSE file at the top of the project tree for copyright
and license details.

openi2pd: packaging/PACMAN.

Documents the PKGBUILD and .SRCINFO contract used by Arch Linux and
Artix Linux packages, their metadata updater and pacman behavior.
-->

# Pacman package contract

Arch Linux and Artix Linux packages use the standard `PKGBUILD` and
`.SRCINFO` formats built with `makepkg` and installed by `pacman`. The
maintained recipes live under [`contrib/arch/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/arch) and
[`contrib/artix/`](https://github.com/daviduhden/openi2pd/tree/main/contrib/artix); distribution-specific instructions
are in [Arch Linux packages](ARCH.md) and [Artix Linux packages](ARTIX.md).

The stable recipes target the published 4.3.1 release source archive and
carry its verified digest from post-publication metadata run `53299564819`
(release record: [4.3.1](../releases/4.3.1.md)). The 4.3.0 and 4.2.0 tagged
trees still reference their matching archives; never invent or copy a digest
from another version.
The TUI depends on `hicolor-icon-theme`. The installed icons derive from the
canonical symbol in `assets/branding/` and follow the
[brand guidelines](../design/BRAND-GUIDELINES.md) and
[iconography](../design/ICONOGRAPHY.md). The recipes use
`options=('!debug')` to avoid an implicit debug package and map temporary
build paths to stable prefixes. The validation helper rejects namcap
errors, unexpected packages and embedded build paths.

## Release and update contract

Each package directory contains a `PKGBUILD`, its paired `.SRCINFO`, and a
maintainer `README.md`. Stable recipes (`contrib/arch/openi2pd/` and the
stable Artix recipe) consume the published release source asset:

```text
https://github.com/daviduhden/openi2pd/releases/download/v<version>/openi2pd-<version>-source.tar.gz
```

The rolling recipes (`contrib/arch/openi2pd-git/` and the rolling Artix
variant, where present) track the reviewed `main` revision using a pinned
`git+https://github.com/daviduhden/openi2pd` source reference; never use a
moving branch without recording the reviewed revision. Real checksums,
versions and source URLs must match the corresponding release metadata:

- `pkgver` equals the product version in `libi2pd/version.h` for stable
  recipes and the reviewed commit/version for rolling recipes.
- `source=()` names the exact release source archive basename (or the
  approved `git+https` source), and `sha256sums=()` contains the actual
  SHA-256 of that downloaded asset (or a deliberate `SKIP` only for a
  rolling VCS source where the package pins the commit in the source
  reference and the checker allows it). Never invent a digest or reuse a
  digest from a different version.
- `pkgrel` starts at `1` for a new upstream `pkgver`. A packaging-only fix
  for the same upstream version increments `pkgrel` (`1` -> `2`); an
  upstream version bump resets it to `1`. The metadata updater accepts
  positive integer or dotted positive integer `pkgrel` values.
- `epoch` is unset (equivalent to `0`). Set an epoch only if a deliberate
  version-scheme change would otherwise break pacman upgrade ordering; it
  is a persistent compatibility decision and must be documented with the
  migration, not used to hide a stale package version.
- `pkgdesc`, `arch`, `license`, `url`, `depends`, `optdepends`,
  `makedepends`, `provides`, `conflicts`, `backup`, `options`,
  split-package fields and install script behavior remain synchronized with
  the package set described in the distribution pages. The split recipes
  set `options=('!debug')`; the TUI package depends on
  `hicolor-icon-theme`; and `CFLAGS`/`CXXFLAGS` map `${srcdir}` with
  `-ffile-prefix-map`, `-fdebug-prefix-map` and `-fmacro-prefix-map` to a
  stable prefix so package payloads do not retain the build path.

`tools/scripts/update-packaging-metadata.pl` is the maintained
synchronizer and checker for versions, source URLs/checksums, RPM,
Homebrew, OpenBSD, man pages, `i2pdctl` and the `contrib/arch`/`contrib/artix`
`PKGBUILD`/`.SRCINFO` metadata. Check metadata with:

```sh
perl tools/scripts/update-packaging-metadata.pl --check
```

After a verified release source asset exists, update the workspace with
its real SHA-256 (this never commits, tags or publishes):

```sh
perl tools/scripts/update-packaging-metadata.pl --write \
  --version X.Y.Z \
  --source-sha256 <64-hex-sha256> \
  --changelog-date "Day Mon DD YYYY"
```

The script validates every target before atomic replacement and updates
the paired `.SRCINFO` values consistently, including version-derived
`depends`/`provides` entries such as `openi2pd=4.3.1-1` and
`openi2pd-git=4.3.1` (the checked-in stable 4.3.1 recipes carry
`4.3.1-1`/`4.3.1`). Its default RPM changelog date
prefers `SOURCE_DATE_EPOCH` in UTC when set, then the top `debian/changelog`
UTC date, and finally a fixed epoch fallback; an invalid `SOURCE_DATE_EPOCH`
is rejected. The read-only inventory checker
`perl scripts/packaging/check-packaging-inventory.pl` and the
`perl-packaging-inventory` Test::More contract additionally check
PKGBUILD/.SRCINFO consistency, version parity, split fields and docs/links
without building or running `makepkg`; both `packaging.yml` and
`validation.yml` run the relevant static checks. The manual `arch-artix.yml`
helper also compares `makepkg --printsrcinfo` output against the checked-in
`.SRCINFO`, checks `I2PD_VERSION` parity, rejects `/var` and `/run/i2pd`
payloads, verifies Artix packages have no systemd unit/libsystemd
dependency, fails on namcap `E:` diagnostics and counts `W:` warnings
against `NAMCAP_MAX_WARNINGS` (default 0), verifies the built package-name
set equals the `.SRCINFO` pkgname list, and extracts payloads to reject
embedded temporary build paths. Namcap runs with `PATH=/usr/bin:/bin` so
root's `/usr/sbin` symlink cannot make `which perl` resolve to an unowned
path (`i2pdctl` interpreter ownership; namcap FS#66430). The exact Artix
hook-dependency warnings for `esysusers`/`etmpfiles` and per-package
relationship warnings for the split TUI/init service packages are counted
as known false positives and do not consume `NAMCAP_MAX_WARNINGS`; every
other warning still must fit the zero budget. The runit service package
explicitly depends on `bash` for its `/bin/sh` scripts. `contrib/ci/arch-build-test.sh --self-test`
exercises those helper predicates. The `packaging.yml` service-contract
job shell-checks every PKGBUILD with `bash -n`. If a recipe adds a field
the updater/checker does not know, update the script and the recipe
together; do not bypass a failed `--check` by hand-editing only
`.SRCINFO`. The script is not a package builder and does not run
`makepkg`.

## Package split and preserved identifiers

Arch and Artix recipes use `openi2pd` package names with
`provides`/`conflicts` declarations for the upstream `i2pd` package (for
example `provides=('i2pd')` and `conflicts=('i2pd')` on the daemon
package), so both cannot own `/usr/bin/i2pd`, `/etc/i2pd` or the service
name at once. The exact split-package names and fields are defined by the
checked-in `PKGBUILD`; verify them before building or publishing. Expected
split components follow the project payload:

- router daemon, configuration, certificates, service definitions,
  sysusers/tmpfiles snippets, man page and licenses;
- `i2pd-tui` consumer binary, man page, desktop entry, AppStream metainfo
  (present in the 4.3.1 sources and 4.3.0 packages with English, Spanish,
  Russian and Simplified Chinese summary/description; the earlier pinned
  4.2.0 recipes keep the 4.2.0 payload without it) and icons, with no
  service or `/etc` files;
- auxiliary native tools and `i2pdctl` with their man pages, independent
  of the daemon;
- filtered documentation/branding, independent of the daemon.

The base recipes set `options=('!debug')` so makepkg emits exactly those
four packages and no implicit `-debug` archive; the TUI package depends on
`hicolor-icon-theme` for its installed icons.

Preserved system identifiers remain `i2pd`, `i2pd-tui`, `i2pd.service`,
`/etc/i2pd`, `/var/lib/i2pd`, `/run/i2pd`, `/var/log/i2pd` and
`/usr/share/i2pd`. The `/etc/openi2pd` alternative is not introduced.
Configuration is installed under `/etc/i2pd` as package-owned configuration
and should be listed in `backup=()` so pacman preserves local changes.

## Pacman backup, `.pacnew` and `.pacsave`

Files listed in `backup=()` (typically `/etc/i2pd/i2pd.conf`,
`/etc/i2pd/tunnels.conf`, `/etc/i2pd/subscriptions.txt`,
`/etc/i2pd/tunnels.conf.d/README` and `/etc/logrotate.d/i2pd`) are tracked
for three-way conflict handling:

- On upgrade, if the installed file differs from both the old and new
  packaged version, pacman writes the new packaged file as
  `<path>.pacnew` and leaves the local file untouched. Review and merge
  with `pacdiff` or a manual diff, then remove the `.pacnew`.
- On removal, a modified backup file is renamed to `<path>.pacsave`
  instead of being deleted (`pacman -R` without `--nosave`). Do not delete
  `.pacsave` blindly; it may contain operator configuration.
- Unmodified files are replaced or removed normally. Package scripts must
  not delete `/var/lib/i2pd` or `/etc/i2pd`; state and keys remain
  administrator data.

The packaged `/etc/i2pd/subscriptions.txt` is a sample. The daemon's live
subscription path is derived from the data directory (`DataDirPath`, via
`addressbook.subscriptions` and related options); do not tell users that
editing the `/etc/i2pd` sample changes live subscriptions unless they pass
that path explicitly. `/var/lib/i2pd` is not package payload on Arch or
Artix: Arch relies on systemd sysusers/tmpfiles hooks and the packaged
unit, while Artix base packages depend on `esysusers` and `etmpfiles` for
the declared sysusers/tmpfiles policy. Keep the state directory mode `0700`
owned by `i2pd` and verify the distribution hooks before starting a
service.

## Installation, no automatic start and local validation

Build and inspect the packages in a disposable container or VM.

```sh
cd contrib/arch/openi2pd
makepkg --printsrcinfo > .SRCINFO
makepkg --syncdeps --cleanbuild
makepkg --packagelist
namcap PKGBUILD
namcap ./*.pkg.tar.*
```

Use a clean chroot or disposable Arch/Artix VM for dependency and install
validation (`makechrootpkg -c -r <chroot>` or an equivalent clean-chroot
setup with `devtools`; exact invocation depends on the host's configured
chroot). Install only local packages:

```sh
sudo pacman -U ./*.pkg.tar.zst
sudo pacman -Ql openi2pd
sudo pacman -Qkk openi2pd
```

Installation must not enable or start a service automatically. Enable and
start the selected init explicitly (`sudo systemctl enable --now i2pd` on a
systemd Arch host; `rc-update add i2pd` / `rc-service i2pd start` or the
Artix equivalent on the selected init). The package does not ship a TUI
service or a second router definition.

No AUR package, official Arch Linux repository package or Artix repository
package is published. To maintain an AUR package locally, keep the
`PKGBUILD`/`.SRCINFO` in a separate local AUR-format checkout, copy the
reviewed recipe, verify checksums, run `makepkg --printsrcinfo` and
`namcap`, and submit/update upstream only under separate explicit
maintainer authorization. Local staging does not constitute AUR
publication, and this repository never pushes to AUR or a distribution
repository.

The manual `arch-artix.yml` workflow is prepared to build the stable and
`openi2pd-git` recipes with `makepkg`, lint with namcap and exercise pacman
install/reinstall/upgrade/remove in Arch and Artix containers from a
deterministic source archive; it validates init files statically and never
starts an init system or service. Because official Arch/Artix container
images set `NoExtract` for `/usr/share/doc`, `/usr/share/man` and
`/usr/share/info`, the helper checks those package-owned paths through
pacman file lists and verifies other installed payload on disk. The
historical run `51612639313` on `79cf34a95` passed all Arch and Artix
stable/git recipe rows through makepkg, `.SRCINFO` comparison, pacman
install/reinstall/upgrade/remove and static init-file validation, but its
namcap step did not fail on `E:` diagnostics or enforce the package set.
[Run 52054829482](https://github.com/daviduhden/openi2pd/actions/runs/52054829482)
passed all ten container rows on `083c2f235` with the stricter checks.
The published 4.3.1 exact-SHA campaign passed all ten Arch and Artix
container rows on `ee73c813d` in
[run 53281992091](https://github.com/daviduhden/openi2pd/actions/runs/53281992091);
the post-publication recipe validation
[run 53321324171](https://github.com/daviduhden/openi2pd/actions/runs/53321324171)
passed on `942358557` after a transient `test-clientcontext-registry`
port-bind failure in `53303844522` (fresh dispatch; clean-chroot skipped).
The historical 4.3.0
[run 53075127925](https://github.com/daviduhden/openi2pd/actions/runs/53075127925)
passed on `089cd1795`, and its post-publication validation
[run 53098420079](https://github.com/daviduhden/openi2pd/actions/runs/53098420079)
passed on `4aed8768c`. The workflow uses local archive inputs, so it does not
download the release asset itself; the Homebrew/package metadata checks bind
the published source digest. The opt-in clean-chroot job and booted init
service/start tests were not executed and remain pending. See
[ARCH.md](ARCH.md), [ARTIX.md](ARTIX.md) and
[COMPATIBILITY.md](COMPATIBILITY.md).
